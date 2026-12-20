#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include "Engine/Source/Gxu/GxuFontFont.h"
#include "Engine/Source/Base/ConvertUTF.h"
#include "Engine/Source/Gxu/GxuFontFace.h"
#include "Engine/Source/Gxu/GxuFont.h"
#include "Engine/Source/Gxu/GxuFontUtil.h"
#include "Engine/Source/Gxu/IGxuFontGlyph.h"
#include "Engine/Source/Services/Texture.h"
#include "Engine/Source/Storm/H/storm.h"

// INLINED
KERNINGHASHKEY& KERNINGHASHKEY::operator=(const KERNINGHASHKEY& key) {
    if (this != &key) {
        this->m_code = key.m_code;
    }

    return *this;
}

// INLINED
bool KERNINGHASHKEY::operator==(const KERNINGHASHKEY& key) {
    return this == &key || this->m_code == key.m_code;
}

// VERIFY: d974db0f auto
// OFFSET: 0x006C2260
const char* CGxFont::GetName() {
    return FontFaceGetFontName(this->m_fontFaceHandle);
}

// VERIFY: 637e266a auto
// OFFSET: 0x006C2270
uint32_t CGxFont::GetPixelSize() {
    return this->m_pixelSize;
}

bool CGxFont::IsHighResolution() const {
    return (this->m_fontFlags & GXU_FONT_FLAG_HIGH_RESOLUTION) != 0;
}

// VERIFY: 3c5dbf73 manual
// OFFSET: 0x006C2280
float CGxFont::FindNearestFixedSize(FT_Face face, float height) {
    if (face->num_fixed_sizes == 0) {
        return height;
    }

    int32_t smallest = 0x7FFFFFFF;

    for (int32_t i = 0; i < face->num_fixed_sizes; i++) {
        if (smallest >= face->available_sizes[i].height) {
            smallest = face->available_sizes[i].height;
        }
    }

    float fixedHeight = PixelToScreenHeight(smallest);

    return fixedHeight < height ? height : fixedHeight;
}

// VERIFY: d7c70ac7 manual
// OFFSET: 0x006C22F0
int32_t CGxFont::UpdateDimensions() {
    FT_Face face = FontFaceGetFace(this->m_fontFaceHandle);

    float height = this->FindNearestFixedSize(face, this->m_fontHeight);
    double minHeight = 2.0 / g_heightPixels;
    height = height > minHeight ? height : minHeight;

    uint32_t pixelSize = static_cast<uint32_t>(ScreenToPixelHeight(0, height));

    if (this->IsHighResolution()) {
        uint32_t maxPixelSize = GXU_FONT_HIGH_RESOLUTION_ATLAS_SIZE;

        if (this->m_fontFlags & 8) {
            maxPixelSize -= 4;
        } else if (this->m_fontFlags & 1) {
            maxPixelSize -= 2;
        }

        if (pixelSize > maxPixelSize) {
            pixelSize = maxPixelSize;
        }

        if (pixelSize == 0) {
            pixelSize = 1;
        }
    } else if (pixelSize > 32) {
        pixelSize = 32;
    } else if (pixelSize == 0) {
        DebugLog("Error, font %s being created with height %g at screen res of %dx%d which is %d pixels!", this->m_fontName, height, g_widthPixels, g_heightPixels, pixelSize);
    }

    this->m_pixelSize = pixelSize;

    int32_t units = face->ascender + abs(face->descender);

    if (units == 0) {
        return 0;
    }

    this->m_cellHeight = pixelSize;

    float baseline = static_cast<float>(pixelSize * face->ascender) / units;
    this->m_baseline = static_cast<uint32_t>(baseline + 0.5);

    if (this->m_fontFlags & 8) {
        this->m_cellHeight = pixelSize + 4;
    } else if (this->m_fontFlags & 1) {
        this->m_cellHeight = pixelSize + 2;
    }

    int32_t result = FT_Set_Pixel_Sizes(face, pixelSize, 0) == FT_Err_Ok;

    this->m_pixelsPerUnit = static_cast<float>(face->size->metrics.x_ppem) / static_cast<float>(face->units_per_EM);

    return result;
}

// VERIFY: c831afcc auto
// OFFSET: 0x006C2480
bool CGxFont::GetGlyphData(GLYPHBITMAPDATA* data, uint32_t code) {
    FT_Face face = FontFaceGetFace(this->m_fontFaceHandle);
    FT_Set_Pixel_Sizes(face, this->m_pixelSize, 0);

    uint32_t padding = 0;

    if (this->m_fontFlags & 8) {
        padding = 4;
    } else if (this->m_fontFlags & 1) {
        padding = 2;
    }

    const bool highResolution = this->IsHighResolution();

    if (highResolution && padding < GXU_FONT_HIGH_RESOLUTION_PADDING) {
        padding = GXU_FONT_HIGH_RESOLUTION_PADDING;
    }

    return IGxuFontGlyphRenderGlyph(face, this->m_pixelSize, code, this->m_baseline, data, this->m_fontFlags & 2, padding, highResolution);
}

// VERIFY: 3597e899 auto
// OFFSET: 0x006C24F0
float CGxFont::GetGlyphBearing(const CHARCODEDESC* desc, bool scaled, float height) {
    if (!scaled) {
        float bearing = desc->m_bitmapData.m_glyphBearing;
        return ceil(bearing);
    }

    float pixelHeight = ScreenToPixelHeight(1, height);
    float scale = pixelHeight / this->m_pixelSize;

    return scale * desc->m_bitmapData.m_glyphBearing;
}

// VERIFY: 29412482 manual
// OFFSET: 0x006C2600
void CGxFont::RegisterEvictNotice(uint32_t texturePage) {
    for (CGxString* string = this->m_strings.Head(); string; string = this->m_strings.Next(string)) {
        string->TexturePageEvicted(texturePage);
    }
}

// VERIFY: 22997850 auto
// OFFSET: 0x006C29A0
int32_t CGxFont::CheckStringGlyphs(const char* string) {
    while (string && *string) {
        int32_t advance;
        uint32_t code = sgetu8(reinterpret_cast<const uint8_t*>(string), &advance);
        string += advance;

        if (code != '\r' && code != '\n' && !this->m_activeCharacters.Ptr(code, HASHKEY_NONE())) {
            return 0;
        }
    }

    return 1;
}

bool CGxFont::TryGetGlyphAdvance(uint32_t code, float& advance) {
    if (!code) {
        return false;
    }

    CHARCODEDESC* desc = this->m_activeCharacters.Ptr(code, HASHKEY_NONE());

    if (desc) {
        advance = desc->m_bitmapData.m_glyphAdvance;
    } else {
        FT_Face face = FontFaceGetFace(this->m_fontFaceHandle);

        if (!IGxuFontGlyphGetAdvance(face, this->m_pixelSize, code, this->m_fontFlags & 2, this->IsHighResolution(), &advance)) {
            return false;
        }
    }

    if (this->m_fontFlags & 8) {
        advance += 1.0f;
    }

    return true;
}

// VERIFY: f8f5bfc8 auto
// OFFSET: 0x006C2A00
float CGxFont::GetGlyphAdvance(uint32_t code) {
    float advance = 0.0f;
    this->TryGetGlyphAdvance(code, advance);
    return advance;
}

// VERIFY: a8a8859d manual
// OFFSET: 0x006C3710
void CGxFont::ClearGlyphs() {
    for (uint32_t i = 0; i < 8; i++) {
        this->m_textureCache[i].Destroy();
    }

    this->m_activeCharacters.Clear();
    this->m_activeCharacterCache.Clear();
    this->m_kernInfo.Clear();
}

// VERIFY: 9be95581 manual
// OFFSET: 0x006C3960
void CGxFont::HandleScreenSizeChange() {
    this->ClearGlyphs();
    this->UpdateDimensions();

    for (CGxString* string = this->m_strings.Head(); string; string = this->m_strings.Next(string)) {
        string->HandleScreenSizeChange();
    }
}

// VERIFY: 4ab2e948 manual
// OFFSET: 0x006C39A0
CGxFont::CGxFont() : m_cellHeight(0), m_pixelsPerUnit(0.0f) {
}

// VERIFY: b72018df manual
// OFFSET: 0x006C3B20
CGxFont::~CGxFont() {
    if (this->m_fontFaceHandle) {
        FontFaceCloseHandle(this->m_fontFaceHandle);
    }

    this->m_fontFaceHandle = nullptr;
    this->ClearGlyphs();
}

// VERIFY: 4d729130 auto
// OFFSET: 0x006C3CB0
int32_t CGxFont::Initialize(const char* name, uint32_t fontFlags, float fontHeight) {
    SStrPrintf(this->m_fontName, sizeof(this->m_fontName), "%s", name);
    this->m_fontHeight = fontHeight;

    if (this->m_fontFaceHandle) {
        FontFaceCloseHandle(this->m_fontFaceHandle);
    }

    this->m_fontFaceHandle = nullptr;
    this->ClearGlyphs();
    this->m_fontFlags = fontFlags;

    if (this->m_fontFaceHandle) {
        FontFaceCloseHandle(this->m_fontFaceHandle);
    }

    this->m_fontFaceHandle = FontFaceGetHandle(name, g_FTLibrary);

    if (!this->m_fontFaceHandle) {
        return 0;
    }

    return this->UpdateDimensions();
}

// VERIFY: 249ead28 manual
// OFFSET: 0x006C3D40
float CGxFont::ComputeStep(uint32_t code, uint32_t nextCode) {
    KERNINGHASHKEY key;
    key.m_code = (code << 16) | (nextCode & 0xFFFF);

    KERNNODE* node = this->m_kernInfo.Ptr(code, key);

    if (node && (node->m_flags & 2)) {
        return node->m_proportionalSpacing;
    }

    float step = 0.0f;

    if (!this->TryGetGlyphAdvance(code, step)) {
        return 0.0f;
    }

    FT_Face face = FontFaceGetFace(this->m_fontFaceHandle);
    FT_UInt leftIndex = FT_Get_Char_Index(face, code);
    FT_UInt rightIndex = FT_Get_Char_Index(face, nextCode);

    FT_Vector kerning;
    kerning.x = 0;

    if (FT_HAS_KERNING(face) && leftIndex && rightIndex) {
        FT_Get_Kerning(face, leftIndex, rightIndex, ft_kerning_unscaled, &kerning);

        if (kerning.x >= 0) {
            kerning.x = 0;
        }
    }

    step = this->m_pixelsPerUnit * kerning.x + step;

    if (!node) {
        node = this->m_kernInfo.New(code, key, 0, 0);
    }

    node->m_flags |= 2;
    node->m_proportionalSpacing = ceil(step);

    return node->m_proportionalSpacing;
}

// VERIFY: 960b7c8a manual
// OFFSET: 0x006C3E80
float CGxFont::ComputeStepFixedWidth(uint32_t code, uint32_t nextCode) {
    KERNINGHASHKEY key;
    key.m_code = (code << 16) | (nextCode & 0xFFFF);

    KERNNODE* node = this->m_kernInfo.Ptr(code, key);

    if (node && (node->m_flags & 1)) {
        return node->m_fixedWidthSpacing;
    }

    float rawAdvance = 0.0f;

    if (!this->TryGetGlyphAdvance(code, rawAdvance)) {
        return 0.0f;
    }

    uint32_t advance = static_cast<uint32_t>(rawAdvance);
    uint32_t result;
    bool cacheable = true;

    if (advance >= this->m_cellHeight) {
        result = this->m_cellHeight;
    } else {
        uint32_t padding = (this->m_cellHeight - advance) & ~1u;
        uint32_t step = this->m_cellHeight - padding / 2;

        float nextRawAdvance = 0.0f;

        if (!this->TryGetGlyphAdvance(nextCode, nextRawAdvance)) {
            cacheable = false;
        }

        uint32_t nextAdvance = static_cast<uint32_t>(nextRawAdvance);

        if (nextAdvance >= this->m_cellHeight) {
            result = step;
        } else {
            uint32_t nextPadding = (this->m_cellHeight - nextAdvance) & ~1u;
            result = step + nextPadding / 2;
        }
    }

    if (cacheable) {
        if (!node) {
            node = this->m_kernInfo.New(code, key, 0, 0);
        }

        node->m_flags |= 1;
        node->m_fixedWidthSpacing = static_cast<float>(result);
    }

    return static_cast<float>(result);
}

CHARCODEDESC* CGxFont::NewCodeDescWithFallback(uint32_t& code) {
    CHARCODEDESC* desc = this->NewCodeDesc(code);

    if (!desc) {
        code = '?';
        desc = this->NewCodeDesc(code);
    }

    return desc;
}

// VERIFY: 141d931e manual
// OFFSET: 0x006C3FC0
CHARCODEDESC* CGxFont::NewCodeDesc(uint32_t code) {
    CHARCODEDESC* desc = this->m_activeCharacters.Ptr(code, HASHKEY_NONE());

    if (desc) {
        this->m_activeCharacterCache.LinkToHead(desc);
        return desc;
    }

    GLYPHBITMAPDATA data;

    if (!this->GetGlyphData(&data, code)) {
        return nullptr;
    }

    TEXTURECACHE* cache = nullptr;
    uint32_t textureNumber;

    for (textureNumber = 0; textureNumber < 8; textureNumber++) {
        TEXTURECACHE* current = &this->m_textureCache[textureNumber];

        if (!current->m_texture || !TextureGetGxTex(current->m_texture, 1, nullptr)) {
            cache = current;
            cache->CreateTexture(this->m_fontFlags & GXU_FONT_FLAG_LINEAR_FILTER, this->IsHighResolution());
            cache->Initialize(this, this->m_cellHeight);
            desc = cache->AllocateNewGlyph(&data);
            break;
        }

        desc = current->AllocateNewGlyph(&data);

        if (desc) {
            cache = current;
            break;
        }
    }

    if (desc) {
        desc->m_textureNumber = textureNumber;
    } else {
        CHARCODEDESC* oldest = this->m_activeCharacterCache.Tail();

        if (oldest) {
            textureNumber = oldest->m_textureNumber;
            uint32_t rowNumber = oldest->m_rowNumber;
            cache = &this->m_textureCache[textureNumber];
            TEXTURECACHEROW* row = &cache->m_textureRows.m_data[rowNumber];

            uint32_t atlasSize = cache->GetAtlasSize();

            row->EvictGlyph(oldest, this, atlasSize, data.m_glyphCellWidth);
            this->RegisterEvictNotice(textureNumber);

            desc = row->CreateNewDesc(&data, rowNumber, this->m_cellHeight, atlasSize);

            if (desc) {
                desc->m_rowNumber = rowNumber;
                desc->m_textureNumber = textureNumber;
            }
        }
    }

    if (desc) {
        this->m_activeCharacters.Insert(desc, code, HASHKEY_NONE());
        this->m_activeCharacterCache.LinkToHead(desc);

        if (cache) {
            cache->MarkDirty(desc);
        }
    }

    return desc;
}
