#include <cstdint>
#include <cstring>
#include "Engine/Source/BlizzardCore/SFile2-Core.h"
#include "Engine/Source/BLPFile/blp.h"
#include "Engine/Source/Gx/Blit.h"
#include "Engine/Source/Images/MippedImg.h"
#include "Engine/Source/Storm/H/storm.h"
#include "Engine/Source/Storm/H/stpl.h"
#include "Engine/Source/Tempest/C2iVector.h"

// STATIC: 0x00AD90B0
uint8_t CBLPFile::s_eightBitAlphaLookup[16] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF };

// STATIC: 0x00AD90C0
uint8_t CBLPFile::s_oneBitAlphaLookup[2] = { 0x00, 0xFF };

// STATIC: 0x00AD90C4
static uint16_t s_oneBitAlpha4444[2] = { 0x0000, 0xF000 };

// STATIC: 0x00AD9188
static uint8_t s_twoBitAlphaMask[4] = { 0x03, 0x0C, 0x30, 0xC0 };

// STATIC: 0x00AD918C
static uint32_t s_twoBitAlphaShift[4] = { 0, 2, 4, 6 };

// STATIC: 0x00AD91A0
static uint32_t s_fourBitAlphaShift[2] = { 2, 6 };

// STATIC: 0x00C79610
static TSGrowableArray<uint8_t> s_blpFileLoadBuffer;

// INLINED
static BlitFormat GetBlitFormat(PIXEL_FORMAT format) {
    // STATIC: 0x00AD91BC
    static BlitFormat blitFmt[NUM_PIXEL_FORMATS] = {
        BlitFormat_Dxt1,
        BlitFormat_Dxt3,
        BlitFormat_Argb8888,
        BlitFormat_Argb1555,
        BlitFormat_Argb4444,
        BlitFormat_Rgb565,
        BlitFormat_Unknown,
        BlitFormat_Dxt5,
        BlitFormat_Unknown,
        BlitFormat_Unknown,
    };

    if (static_cast<uint32_t>(format) >= NUM_PIXEL_FORMATS) {
        return BlitFormat_Unknown;
    }

    return blitFmt[format];
}

// VERIFY: 57cc221c manual
// OFFSET: 0x004B58D0
CBLPFile::CBLPFile() {
    this->m_images = nullptr;
    this->m_quality = 100;
    memset(&this->m_header, 0, sizeof(this->m_header));
    this->m_header.m_hasMips &= ~0x10;
    this->m_header.m_magic = BLP_MAGIC_BLP2;
    this->m_header.m_formatVersion = 1;
    this->m_header.m_preferredFormat = PIXEL_ARGB8888;
    this->m_inMemoryImage = nullptr;
    this->m_numLevels = 0;
    this->m_lockDecompMem = nullptr;
    this->m_mipMapAlgorithm = MMA_BOX;
}

// INLINED
CBLPFile::~CBLPFile() {
    this->Close();
}

// INLINED
uint32_t CBLPFile::HasMips() const {
    return this->m_header.m_hasMips & 0xF;
}

// INLINED
int32_t CBLPFile::IsValidMip(uint32_t mipLevel) const {
    return mipLevel < this->m_numLevels;
}

// VERIFY: e564938b manual
// OFFSET: 0x006AE8B0
void CBLPFile::Close() {
    if (this->m_lockDecompMem) {
        SMemFree(this->m_lockDecompMem, __FILE__, __LINE__, 0);
        this->m_lockDecompMem = nullptr;
    }
    this->m_inMemoryImage = nullptr;
    this->m_numLevels = 0;

    if (this->m_images) {
        SMemFree(this->m_images, __FILE__, __LINE__, 0);
    }

    this->m_images = nullptr;
}

// VERIFY: 507be47e auto
// OFFSET: 0x006AE8E0
int32_t CBLPFile::ValidateHeader(const BLPHeader& header) {
    return header.m_magic == BLP_MAGIC_BLP2 && header.m_formatVersion == 1;
}

// VERIFY: ec3a562c manual
// OFFSET: 0x006AE900
int32_t CBLPFile::Source(void* data, uint32_t size) {
    this->Close();

    // Compact BLP2 files put the first DXT/raw mip immediately after the
    // offset and size tables. Only paletted images require the extra 1 KiB.
    constexpr uint32_t baseSize = offsetof(BLPHeader, m_extended);
    if (!data || size < baseSize) {
        return 0;
    }

    BLPHeader& header = this->m_header;
    memcpy(&header, data, baseSize);
    if (!ValidateHeader(header) || !header.m_width || !header.m_height ||
        header.m_width > 16384 || header.m_height > 16384) {
        return 0;
    }

    uint32_t headerSize = baseSize;
    if (header.m_colorEncoding == COLOR_PAL) {
        headerSize = sizeof(BLPHeader);
        if (size < headerSize || (header.m_alphaSize != ALPHA_0 && header.m_alphaSize != ALPHA_1 &&
            header.m_alphaSize != ALPHA_4 && header.m_alphaSize != ALPHA_8)) {
            return 0;
        }
        memcpy(header.m_extended.m_palette, static_cast<const uint8_t*>(data) + baseSize, sizeof(header.m_extended.m_palette));
    } else if (header.m_colorEncoding == COLOR_DXT) {
        if (header.m_preferredFormat != PIXEL_DXT1 && header.m_preferredFormat != PIXEL_DXT3 &&
            header.m_preferredFormat != PIXEL_DXT5) {
            return 0;
        }
    } else if (header.m_colorEncoding != COLOR_RAW) {
        return 0;
    }

    // Some exporters leave the DXT selector at zero on uncompressed images.
    if (header.m_colorEncoding != COLOR_DXT && header.m_preferredFormat != PIXEL_UNSPECIFIED &&
        (header.m_preferredFormat < PIXEL_ARGB8888 || header.m_preferredFormat > PIXEL_RGB565)) {
        header.m_preferredFormat = header.m_colorEncoding == COLOR_PAL ? PIXEL_UNSPECIFIED : PIXEL_ARGB8888;
    }

    const uint32_t levels = this->HasMips() ? CalcLevelCount(header.m_width, header.m_height) : 1;
    uint32_t validLevels = 0;
    for (; validLevels < levels && validLevels < BLP_MIP_SLOTS; ++validLevels) {
        const uint32_t offset = header.m_mipOffsets[validLevels];
        const uint32_t length = header.m_mipSizes[validLevels];
        // Some exporters list a final 1x1 block at EOF without writing it.
        // Only expose the contiguous, fully validated prefix. A missing or
        // invalid base level still fails the validLevels check below.
        if (!length || offset < headerSize || offset > size || length > size - offset) {
            break;
        }

        const uint64_t pixels = this->Pixels(validLevels);
        uint64_t required = pixels * 4;
        if (header.m_colorEncoding == COLOR_PAL) {
            required = pixels + (pixels * header.m_alphaSize + 7) / 8;
        } else if (header.m_colorEncoding == COLOR_DXT) {
            required = CalcLevelSize(validLevels, header.m_width, header.m_height, header.m_preferredFormat);
        }
        if (length < required) {
            break;
        }
    }
    if (!validLevels) {
        return 0;
    }

    this->m_inMemoryNeedsFree = 0;
    this->m_inMemoryImage = data;
    this->m_numLevels = validLevels;
    return 1;
}

// VERIFY: 3d010c6b manual
// OFFSET: 0x006AE990
void CBLPFile::DecompPalFastPath(uint8_t* out, const void* in, uint32_t count) {
#ifdef WOWDECOMP_ARCH_64
    uint32_t* dst = reinterpret_cast<uint32_t*>(out);
    const uint8_t* indices = static_cast<const uint8_t*>(in);
    const uint8_t* alpha = indices + count;
    const uint32_t* pal = reinterpret_cast<const uint32_t*>(this->m_header.m_extended.m_palette);

    uint32_t i = 0;
    for (; i + 4 <= count; i += 4) {
        dst[i + 0] = (pal[indices[i + 0]] & 0x00FFFFFFu) | (static_cast<uint32_t>(alpha[i + 0]) << 24);
        dst[i + 1] = (pal[indices[i + 1]] & 0x00FFFFFFu) | (static_cast<uint32_t>(alpha[i + 1]) << 24);
        dst[i + 2] = (pal[indices[i + 2]] & 0x00FFFFFFu) | (static_cast<uint32_t>(alpha[i + 2]) << 24);
        dst[i + 3] = (pal[indices[i + 3]] & 0x00FFFFFFu) | (static_cast<uint32_t>(alpha[i + 3]) << 24);
    }
    for (; i < count; i++) {
        dst[i] = (pal[indices[i]] & 0x00FFFFFFu) | (static_cast<uint32_t>(alpha[i]) << 24);
    }
#else
    BlpPalPixel* pixels = reinterpret_cast<BlpPalPixel*>(out);
    const uint8_t* indices = static_cast<const uint8_t*>(in);

    for (uint32_t i = count; i; i--) {
        *pixels = this->m_header.m_extended.m_palette[*indices];
        pixels->m_pad = indices[count];
        pixels++;
        indices++;
    }
#endif
}

// VERIFY: 9923d899 manual
// OFFSET: 0x006AE9E0
void CBLPFile::DecompPalARGB8888(uint8_t* out, const void* in, uint32_t count) {
#ifdef WOWDECOMP_ARCH_64
    uint32_t* dst = reinterpret_cast<uint32_t*>(out);
    const uint8_t* indices = static_cast<const uint8_t*>(in);
    const uint8_t* alpha = indices + count;
    const uint32_t* pal = reinterpret_cast<const uint32_t*>(this->m_header.m_extended.m_palette);

    switch (this->m_header.m_alphaSize) {
        case ALPHA_1: {
            uint32_t bytes = count >> 3;
            uint32_t idx = 0;

            for (uint32_t i = 0; i < bytes; i++) {
                uint8_t bits = alpha[i];
                dst[idx + 0] = (pal[indices[idx + 0]] & 0x00FFFFFFu) | (static_cast<uint32_t>(CBLPFile::s_oneBitAlphaLookup[(bits >> 0) & 1]) << 24);
                dst[idx + 1] = (pal[indices[idx + 1]] & 0x00FFFFFFu) | (static_cast<uint32_t>(CBLPFile::s_oneBitAlphaLookup[(bits >> 1) & 1]) << 24);
                dst[idx + 2] = (pal[indices[idx + 2]] & 0x00FFFFFFu) | (static_cast<uint32_t>(CBLPFile::s_oneBitAlphaLookup[(bits >> 2) & 1]) << 24);
                dst[idx + 3] = (pal[indices[idx + 3]] & 0x00FFFFFFu) | (static_cast<uint32_t>(CBLPFile::s_oneBitAlphaLookup[(bits >> 3) & 1]) << 24);
                dst[idx + 4] = (pal[indices[idx + 4]] & 0x00FFFFFFu) | (static_cast<uint32_t>(CBLPFile::s_oneBitAlphaLookup[(bits >> 4) & 1]) << 24);
                dst[idx + 5] = (pal[indices[idx + 5]] & 0x00FFFFFFu) | (static_cast<uint32_t>(CBLPFile::s_oneBitAlphaLookup[(bits >> 5) & 1]) << 24);
                dst[idx + 6] = (pal[indices[idx + 6]] & 0x00FFFFFFu) | (static_cast<uint32_t>(CBLPFile::s_oneBitAlphaLookup[(bits >> 6) & 1]) << 24);
                dst[idx + 7] = (pal[indices[idx + 7]] & 0x00FFFFFFu) | (static_cast<uint32_t>(CBLPFile::s_oneBitAlphaLookup[(bits >> 7) & 1]) << 24);
                idx += 8;
            }

            if (count & 7) {
                uint8_t bits = alpha[bytes];
                for (uint32_t bit = count & 7; bit; bit--) {
                    dst[idx] = (pal[indices[idx]] & 0x00FFFFFFu) | (static_cast<uint32_t>(CBLPFile::s_oneBitAlphaLookup[bits & 1]) << 24);
                    bits >>= 1;
                    idx++;
                }
            }
            break;
        }

        case ALPHA_4: {
            uint32_t idx = 0;
            for (uint32_t i = count >> 1; i; i--) {
                uint8_t ab = *alpha++;
                dst[idx + 0] = (pal[indices[idx + 0]] & 0x00FFFFFFu) | (static_cast<uint32_t>(CBLPFile::s_eightBitAlphaLookup[ab & 0xF]) << 24);
                dst[idx + 1] = (pal[indices[idx + 1]] & 0x00FFFFFFu) | (static_cast<uint32_t>(CBLPFile::s_eightBitAlphaLookup[ab >> 4]) << 24);
                idx += 2;
            }
            if (count & 1) {
                dst[idx] = (pal[indices[idx]] & 0x00FFFFFFu) | (static_cast<uint32_t>(CBLPFile::s_eightBitAlphaLookup[*alpha & 0xF]) << 24);
            }
            break;
        }

        case ALPHA_8: {
            this->DecompPalFastPath(out, in, count);
            break;
        }

        default: {
            for (uint32_t i = 0; i < count; i++) {
                dst[i] = (pal[indices[i]] & 0x00FFFFFFu) | 0xFF000000u;
            }
            break;
        }
    }
#else
    BlpPalPixel* pixels = reinterpret_cast<BlpPalPixel*>(out);
    const uint8_t* indices = static_cast<const uint8_t*>(in);

    for (uint32_t i = 0; i < count; i++) {
        pixels[i] = this->m_header.m_extended.m_palette[*indices];
        pixels[i].m_pad = 0xFF;
        indices++;
    }

    const uint8_t* alpha = indices;

    switch (this->m_header.m_alphaSize) {
        case ALPHA_1: {
            uint32_t bytes = count >> 3;

            for (uint32_t i = 0; i < bytes; i++) {
                uint8_t bits = alpha[i];

                for (uint32_t bit = 0; bit < 8; bit++) {
                    pixels->m_pad = CBLPFile::s_oneBitAlphaLookup[bits & 1];
                    bits >>= 1;
                    pixels++;
                }
            }

            if (count & 7) {
                uint8_t bits = alpha[bytes];

                for (uint32_t bit = count & 7; bit; bit--) {
                    pixels->m_pad = CBLPFile::s_oneBitAlphaLookup[bits & 1];
                    bits >>= 1;
                    pixels++;
                }
            }

            break;
        }

        case ALPHA_4: {
            for (uint32_t i = count >> 1; i; i--) {
                pixels[0].m_pad = CBLPFile::s_eightBitAlphaLookup[*alpha & 0xF];
                pixels[1].m_pad = CBLPFile::s_eightBitAlphaLookup[*alpha >> 4];
                pixels += 2;
                alpha++;
            }

            if (count & 1) {
                pixels->m_pad = CBLPFile::s_eightBitAlphaLookup[*alpha & 0xF];
            }

            break;
        }

        case ALPHA_8: {
            for (uint32_t i = 0; i < count; i++) {
                pixels[i].m_pad = *alpha;
                alpha++;
            }

            break;
        }
    }
#endif
}

// VERIFY: 3802cef8 manual
// OFFSET: 0x006AEBA0
void CBLPFile::DecompPalARGB4444DitherFloydSteinberg(uint8_t* out, const void* in, uint32_t width, uint32_t height) {
    // STATIC: 0x00C61550
    static int32_t s_errors[2][1026][3];

    uint16_t* pixels = reinterpret_cast<uint16_t*>(out);
    const uint8_t* indices = static_cast<const uint8_t*>(in);

    memset(s_errors, 0, (width + 2) * sizeof(s_errors[0][0]));

    for (uint32_t y = 0; y < height; y++) {
        int32_t (*next)[3] = &s_errors[(y - 1) & 1][1];
        int32_t (*current)[3] = &s_errors[y & 1][1];

        next[-1][1] = 0;
        next[-1][2] = 0;
        next[-1][0] = 0;
        next[0][2] = 0;
        next[0][1] = 0;
        next[0][0] = 0;

        for (uint32_t x = 0; x < width; x++) {
            const BlpPalPixel& color = this->m_header.m_extended.m_palette[indices[x]];

            int32_t r = (current[x][0] >> 4) + (color.m_r << 16);
            int32_t g = (current[x][1] >> 4) + (color.m_g << 16);
            int32_t b = (current[x][2] >> 4) + (color.m_b << 16);

            int32_t quantB = (b + 0x80000) & 0xFFF00000;
            int32_t quantG = (g + 0x80000) & 0xFFF00000;
            int32_t quantR = (r + 0x80000) & 0xFFF00000;

            int32_t outR = quantR >> 20;
            int32_t outG = quantG >> 20;
            int32_t outB = quantB >> 20;

            outR = outR < 0 ? 0 : (outR > 15 ? 15 : outR);
            outG = outG < 0 ? 0 : (outG > 15 ? 15 : outG);
            outB = outB < 0 ? 0 : (outB > 15 ? 15 : outB);

            pixels[x] = static_cast<uint16_t>((((outR << 4) | outG) << 4) | outB);

            int32_t errorR = r - quantR;
            int32_t errorG = g - quantG;
            int32_t errorB = b - quantB;

            current[x + 1][0] += 7 * errorR;
            current[x + 1][1] += 7 * errorG;
            current[x + 1][2] += 7 * errorB;
            (next + x)[-1][0] += 5 * errorR;
            (next + x)[-1][1] += 5 * errorG;
            (next + x)[-1][2] += 5 * errorB;
            next[x][0] += 3 * errorR;
            next[x][1] += 3 * errorG;
            next[x][2] += 3 * errorB;
            next[x + 1][1] = errorG;
            next[x + 1][2] = errorB;
            next[x + 1][0] = errorR;
        }

        indices += width;
        pixels += width;
    }

    uint32_t count = width * height;
    uint16_t* pixel = reinterpret_cast<uint16_t*>(out);
    const uint8_t* alpha = indices;

    switch (this->m_header.m_alphaSize) {
        case ALPHA_1: {
            uint32_t mask = 1;

            for (; count; count--) {
                *pixel |= s_oneBitAlpha4444[(*alpha & mask) != 0];
                mask += mask;
                pixel++;

                if (mask >= 0x100) {
                    mask = 1;
                    alpha++;
                }
            }

            break;
        }

        case ALPHA_4: {
            for (uint32_t i = 0; i < count; i++) {
                if (i & 1) {
                    *pixel |= (*alpha & 0xF0) << 8;
                    alpha++;
                } else {
                    *pixel |= static_cast<uint16_t>(*alpha << 12);
                }

                pixel++;
            }

            break;
        }

        case ALPHA_8: {
            for (; count; count--) {
                *pixel |= (*alpha & 0xF0) << 8;
                pixel++;
                alpha++;
            }

            break;
        }
    }
}

// VERIFY: c92f17c6 manual
// OFFSET: 0x006AEE70
void CBLPFile::DecompPalARGB1555DitherFloydSteinberg(uint8_t* out, const void* in, uint32_t width, uint32_t height) {
    // STATIC: 0x00C67580
    static int32_t s_errors[2][1026][3];

    uint16_t* pixels = reinterpret_cast<uint16_t*>(out);
    const uint8_t* indices = static_cast<const uint8_t*>(in);

    memset(s_errors, 0, (width + 2) * sizeof(s_errors[0][0]));

    for (uint32_t y = 0; y < height; y++) {
        int32_t (*next)[3] = &s_errors[(y - 1) & 1][1];
        int32_t (*current)[3] = &s_errors[y & 1][1];

        next[-1][1] = 0;
        next[-1][2] = 0;
        next[-1][0] = 0;
        next[0][2] = 0;
        next[0][1] = 0;
        next[0][0] = 0;

        for (uint32_t x = 0; x < width; x++) {
            const BlpPalPixel& color = this->m_header.m_extended.m_palette[indices[x]];

            int32_t r = (current[x][0] >> 4) + (color.m_r << 16);
            int32_t g = (current[x][1] >> 4) + (color.m_g << 16);
            int32_t b = (current[x][2] >> 4) + (color.m_b << 16);

            int32_t quantB = (b + 0x40000) & 0xFFF80000;
            int32_t quantG = (g + 0x40000) & 0xFFF80000;
            int32_t quantR = (r + 0x40000) & 0xFFF80000;

            int32_t outR = quantR >> 19;
            int32_t outG = quantG >> 19;
            int32_t outB = quantB >> 19;

            outR = outR < 0 ? 0 : (outR > 31 ? 31 : outR);
            outG = outG < 0 ? 0 : (outG > 31 ? 31 : outG);
            outB = outB < 0 ? 0 : (outB > 31 ? 31 : outB);

            pixels[x] = static_cast<uint16_t>((((outR << 5) | outG) << 5) | outB);

            int32_t errorR = r - quantR;
            int32_t errorG = g - quantG;
            int32_t errorB = b - quantB;

            current[x + 1][0] += 7 * errorR;
            current[x + 1][1] += 7 * errorG;
            current[x + 1][2] += 7 * errorB;
            (next + x)[-1][0] += 5 * errorR;
            (next + x)[-1][1] += 5 * errorG;
            (next + x)[-1][2] += 5 * errorB;
            next[x][0] += 3 * errorR;
            next[x][1] += 3 * errorG;
            next[x][2] += 3 * errorB;
            next[x + 1][1] = errorG;
            next[x + 1][2] = errorB;
            next[x + 1][0] = errorR;
        }

        indices += width;
        pixels += width;
    }

    uint32_t count = width * height;
    uint16_t* pixel = reinterpret_cast<uint16_t*>(out);
    const uint8_t* alpha = indices;
    uint32_t shift = 0;

    switch (this->m_header.m_alphaSize) {
        case ALPHA_1: {
            for (; count; count--) {
                *pixel |= static_cast<uint16_t>((*alpha & (1 << shift)) << (15 - shift));
                shift++;
                pixel++;

                if (shift >= 8) {
                    shift = 0;
                    alpha++;
                }
            }

            break;
        }

        case ALPHA_4: {
            for (; count; count--) {
                if (shift) {
                    shift = 0;
                    *pixel |= (*alpha & 0x80) << 8;
                    alpha++;
                } else {
                    *pixel |= static_cast<uint16_t>((*alpha & 0xFFF8) << 12);
                    shift = this->m_header.m_alphaSize;
                }

                pixel++;
            }

            break;
        }

        case ALPHA_8: {
            for (; count; count--) {
                *pixel |= (*alpha & 0x80) << 8;
                pixel++;
                alpha++;
            }

            break;
        }
    }
}

// VERIFY: 87e7bd46 manual
// OFFSET: 0x006AF140
void CBLPFile::DecompPalARGB565DitherFloydSteinberg(uint8_t* out, const void* in, uint32_t width, uint32_t height) {
    // STATIC: 0x00C6D5B0
    static int32_t s_errors[2][1026][3];

    uint16_t* pixels = reinterpret_cast<uint16_t*>(out);
    const uint8_t* indices = static_cast<const uint8_t*>(in);

    memset(s_errors, 0, (width + 2) * sizeof(s_errors[0][0]));

    for (uint32_t y = 0; y < height; y++) {
        int32_t (*next)[3] = &s_errors[(y - 1) & 1][1];
        int32_t (*current)[3] = &s_errors[y & 1][1];

        next[-1][1] = 0;
        next[-1][2] = 0;
        next[-1][0] = 0;
        next[0][2] = 0;
        next[0][1] = 0;
        next[0][0] = 0;

        for (uint32_t x = 0; x < width; x++) {
            const BlpPalPixel& color = this->m_header.m_extended.m_palette[indices[x]];

            int32_t r = (current[x][0] >> 4) + (color.m_r << 16);
            int32_t g = (current[x][1] >> 4) + (color.m_g << 16);
            int32_t b = (current[x][2] >> 4) + (color.m_b << 16);

            int32_t quantB = (b + 0x40000) & 0xFFF80000;
            int32_t quantG = (g + 0x20000) & 0xFFFC0000;
            int32_t quantR = (r + 0x40000) & 0xFFF80000;

            int32_t outR = quantR >> 19;
            int32_t outG = quantG >> 18;
            int32_t outB = quantB >> 19;

            outR = outR < 0 ? 0 : (outR > 31 ? 31 : outR);
            outG = outG < 0 ? 0 : (outG > 63 ? 63 : outG);
            outB = outB < 0 ? 0 : (outB > 31 ? 31 : outB);

            pixels[x] = static_cast<uint16_t>((((outR << 6) | outG) << 5) | outB);

            int32_t errorR = r - quantR;
            int32_t errorG = g - quantG;
            int32_t errorB = b - quantB;

            current[x + 1][0] += 7 * errorR;
            current[x + 1][1] += 7 * errorG;
            current[x + 1][2] += 7 * errorB;
            (next + x)[-1][0] += 5 * errorR;
            (next + x)[-1][1] += 5 * errorG;
            (next + x)[-1][2] += 5 * errorB;
            next[x][0] += 3 * errorR;
            next[x][1] += 3 * errorG;
            next[x][2] += 3 * errorB;
            next[x + 1][1] = errorG;
            next[x + 1][0] = errorR;
            next[x + 1][2] = errorB;
        }

        indices += width;
        pixels += width;
    }
}

// VERIFY: 696ab781 manual
// OFFSET: 0x006AF340
void CBLPFile::DecompPalARGB2565DitherFloydSteinberg(uint8_t* out, const void* in, uint32_t width, uint32_t height) {
    // STATIC: 0x00C735E0
    static int32_t s_errors[2][1026][3];

    uint16_t* pixels = reinterpret_cast<uint16_t*>(out);
    const uint8_t* indices = static_cast<const uint8_t*>(in);

    memset(s_errors, 0, (width + 2) * sizeof(s_errors[0][0]));

    for (uint32_t y = 0; y < height; y++) {
        int32_t (*next)[3] = &s_errors[(y - 1) & 1][1];
        int32_t (*current)[3] = &s_errors[y & 1][1];

        next[-1][1] = 0;
        next[-1][2] = 0;
        next[-1][0] = 0;
        next[0][2] = 0;
        next[0][1] = 0;
        next[0][0] = 0;

        for (uint32_t x = 0; x < width; x++) {
            const BlpPalPixel& color = this->m_header.m_extended.m_palette[indices[x]];

            int32_t r = (current[x][0] >> 4) + (color.m_r << 16);
            int32_t g = (current[x][1] >> 4) + (color.m_g << 16);
            int32_t b = (current[x][2] >> 4) + (color.m_b << 16);

            int32_t quantB = (b + 0x40000) & 0xFFF80000;
            int32_t quantG = (g + 0x20000) & 0xFFFC0000;
            int32_t quantR = (r + 0x40000) & 0xFFF80000;

            int32_t outR = quantR >> 19;
            int32_t outG = quantG >> 18;
            int32_t outB = quantB >> 19;

            outR = outR < 0 ? 0 : (outR > 31 ? 31 : outR);
            outG = outG < 0 ? 0 : (outG > 63 ? 63 : outG);
            outB = outB < 0 ? 0 : (outB > 31 ? 31 : outB);

            pixels[x] = static_cast<uint16_t>((((outR << 6) | outG) << 5) | outB);

            int32_t errorR = r - quantR;
            int32_t errorG = g - quantG;
            int32_t errorB = b - quantB;

            current[x + 1][0] += 7 * errorR;
            current[x + 1][1] += 7 * errorG;
            current[x + 1][2] += 7 * errorB;
            (next + x)[-1][0] += 5 * errorR;
            (next + x)[-1][1] += 5 * errorG;
            (next + x)[-1][2] += 5 * errorB;
            next[x][0] += 3 * errorR;
            next[x][1] += 3 * errorG;
            next[x][2] += 3 * errorB;
            next[x + 1][1] = errorG;
            next[x + 1][2] = errorB;
            next[x + 1][0] = errorR;
        }

        indices += width;
        pixels += width;
    }

    uint32_t count = width * height;
    uint8_t* alphaOut = reinterpret_cast<uint8_t*>(pixels);
    const uint8_t* alpha = indices;

    switch (this->m_header.m_alphaSize) {
        case ALPHA_1: {
            for (uint32_t i = 0; i < count; i++) {
                uint8_t* dest = alphaOut + (i >> 2);
                uint8_t value = static_cast<uint8_t>(((alpha[i >> 3] >> (i & 7)) * 2) << s_twoBitAlphaShift[i & 3]);
                *dest = (*dest & ~s_twoBitAlphaMask[i & 3]) | value;
            }

            break;
        }

        case ALPHA_4: {
            for (uint32_t i = 0; i < count; i++) {
                uint8_t* dest = alphaOut + (i >> 2);
                uint8_t value = static_cast<uint8_t>((alpha[i >> 1] >> s_fourBitAlphaShift[i & 1]) << s_twoBitAlphaShift[i & 3]);
                *dest = (*dest & ~s_twoBitAlphaMask[i & 3]) | value;
            }

            break;
        }

        case ALPHA_8: {
            for (uint32_t i = 0; i < count; i++) {
                uint8_t* dest = alphaOut + (i >> 2);
                uint8_t value = static_cast<uint8_t>((alpha[i] >> 6) << s_twoBitAlphaShift[i & 3]);
                *dest = (*dest & ~s_twoBitAlphaMask[i & 3]) | value;
            }

            break;
        }
    }
}

// VERIFY: 083826a8 auto
// OFFSET: 0x006AF660
uint32_t CBLPFile::Width(uint32_t mipLevel) const {
    uint32_t width = this->m_header.m_width >> mipLevel;
    return width > 1 ? width : 1;
}

// VERIFY: 2983056f auto
// OFFSET: 0x006AF680
uint32_t CBLPFile::Height(uint32_t mipLevel) const {
    uint32_t height = this->m_header.m_height >> mipLevel;
    return height > 1 ? height : 1;
}

// VERIFY: 6efde90e auto
// OFFSET: 0x006AF6A0
uint32_t CBLPFile::Pixels(uint32_t mipLevel) const {
    return this->Height(mipLevel) * this->Width(mipLevel);
}

// VERIFY: c1020237 manual
// OFFSET: 0x006AF6E0
int32_t CBLPFile::Unlock(uint32_t mipLevel) {
    if (this->m_lockDecompMem) {
        SMemFree(this->m_lockDecompMem, __FILE__, __LINE__, 0);
        this->m_lockDecompMem = nullptr;
    }

    return this->IsValidMip(mipLevel);
}

// VERIFY: ebad915e auto
// OFFSET: 0x006AF730
int32_t CBLPFile::GetFormatSize(PIXEL_FORMAT format, uint32_t mipLevel, uint32_t* size, uint32_t* stride) const {
    uint32_t width = this->Width(mipLevel);
    uint32_t height = this->Height(mipLevel);
    uint32_t pixels = width * height;
    uint32_t alphaBytes = (pixels + 3) / 4;

    switch (format) {
        case PIXEL_ARGB8888:
            *size = 4 * pixels;
            *stride = 4 * width;
            return 1;

        case PIXEL_ARGB1555:
        case PIXEL_ARGB4444:
        case PIXEL_RGB565:
            *size = 2 * pixels;
            *stride = 2 * width;
            return 1;

        case PIXEL_ARGB2565:
            *size = alphaBytes + 2 * pixels;
            *stride = 2 * width;
            return 1;

        default:
            *size = 0;
            *stride = 0;
            return 0;
    }
}

// VERIFY: a7900f2e manual
// OFFSET: 0x006AF810
int32_t CBLPFile::DecompPalDither(PIXEL_FORMAT format, uint32_t mipLevel, uint8_t* out, const void* in) {
    // The 16-bit dithering paths have two fixed 1024-pixel error rows.
    if (format != PIXEL_ARGB8888 && this->Width(mipLevel) > 1024) {
        return 0;
    }

    switch (format) {
        case PIXEL_ARGB8888: {
            uint32_t pixels = this->Pixels(mipLevel);

            if (this->m_header.m_alphaSize == ALPHA_8) {
                this->DecompPalFastPath(out, in, pixels);
            } else {
                this->DecompPalARGB8888(out, in, pixels);
            }

            return 1;
        }

        case PIXEL_ARGB1555:
            this->DecompPalARGB1555DitherFloydSteinberg(out, in, this->Width(mipLevel), this->Height(mipLevel));
            return 1;

        case PIXEL_ARGB4444:
            this->DecompPalARGB4444DitherFloydSteinberg(out, in, this->Width(mipLevel), this->Height(mipLevel));
            return 1;

        case PIXEL_RGB565:
            this->DecompPalARGB565DitherFloydSteinberg(out, in, this->Width(mipLevel), this->Height(mipLevel));
            return 1;

        case PIXEL_ARGB2565:
            this->DecompPalARGB2565DitherFloydSteinberg(out, in, this->Width(mipLevel), this->Height(mipLevel));
            return 1;

        default:
            return 0;
    }
}

// VERIFY: 53c2d8d4 manual
// OFFSET: 0x006AF990
int32_t CBLPFile::Lock(PIXEL_FORMAT format, uint32_t mipLevel, uint8_t*& data, uint32_t& stride) {
    if (!this->m_inMemoryImage) {
        SErrSetLastError(STORM_ERROR_INVALID_PARAMETER);
        return 0;
    }

    this->m_lockDecompMem = nullptr;

    if (!this->IsValidMip(mipLevel)) {
        return 0;
    }

    uint8_t* image = static_cast<uint8_t*>(this->m_inMemoryImage) + this->m_header.m_mipOffsets[mipLevel];

    if (!this->m_header.m_mipSizes[mipLevel]) {
        return 0;
    }

    switch (this->m_header.m_colorEncoding) {
        case COLOR_PAL: {
            uint32_t size;
            if (!this->GetFormatSize(format, mipLevel, &size, &stride)) {
                return 0;
            }

            data = static_cast<uint8_t*>(SMemAlloc(size, __FILE__, __LINE__, 0));
            if (!data || !this->DecompPalDither(format, mipLevel, data, image)) {
                if (data) SMemFree(data, __FILE__, __LINE__, 0);
                return 0;
            }
            this->m_lockDecompMem = data;

            return 1;
        }

        case COLOR_DXT: {
            switch (format) {
                case PIXEL_DXT1:
                case PIXEL_DXT3:
                case PIXEL_DXT5:
                    if (format != this->m_header.m_preferredFormat) return 0;
                    data = image;
                    return 1;

                case PIXEL_ARGB8888:
                case PIXEL_ARGB1555:
                case PIXEL_ARGB4444:
                case PIXEL_RGB565: {
                    uint32_t size;
                    if (!this->GetFormatSize(format, mipLevel, &size, &stride)) {
                        return 0;
                    }

                    BlitFormat inFormat = GetBlitFormat(static_cast<PIXEL_FORMAT>(this->m_header.m_preferredFormat));
                    BlitFormat outFormat = GetBlitFormat(format);

                    if (inFormat == BlitFormat_Unknown) {
                        return 0;
                    }

                    data = static_cast<uint8_t*>(SMemAlloc(size, __FILE__, __LINE__, 0));
                    if (!data) return 0;

                    uint32_t width = this->Width(mipLevel);
                    uint32_t height = this->Height(mipLevel);
                    C2iVector blitSize = { static_cast<int32_t>(width), static_cast<int32_t>(height) };

                    if (Blit(blitSize, BlitAlpha_0, image, CalcRowStride(inFormat, width, height), inFormat, data, stride, outFormat)) {
                        this->m_lockDecompMem = data;
                        return 1;
                    }

                    SMemFree(data, __FILE__, __LINE__, 0);
                    return 0;
                }

                default:
                    return 0;
            }
        }

        case COLOR_RAW:
            if (format != PIXEL_ARGB8888) return 0;
            stride = this->Width(mipLevel) * 4;
            data = image;
            return 1;

        default:
            return 0;
    }
}

// VERIFY: 8029449e manual
// OFFSET: 0x006AFB70
int32_t CBLPFile::LockChain(PIXEL_FORMAT format, MipBits*& images, uint32_t mipLevel) {
    if (!this->m_inMemoryImage || !this->IsValidMip(mipLevel)) {
        return 0;
    }

    const uint32_t levelCount = CalcLevelCount(this->Width(mipLevel), this->Height(mipLevel));
    MipBits* allocated = nullptr;

    if (images) {
        MippedImgSet(format, this->Width(mipLevel), this->Height(mipLevel), images);
    } else {
        allocated = MippedImgAllocA(format, this->Width(mipLevel), this->Height(mipLevel), __FILE__, __LINE__);
        images = allocated;

        if (!allocated) {
            return 0;
        }
    }

    uint32_t i = 0;
    for (; i < levelCount && mipLevel < this->m_numLevels; i++, mipLevel++) {
        uint8_t* data;
        uint32_t stride;

        if (!this->Lock(format, mipLevel, data, stride)) {
            if (allocated) {
                SMemFree(allocated, __FILE__, __LINE__, 0);
                images = nullptr;
            }

            return 0;
        }

        memcpy(images[i].m_mip[0], data, CalcLevelSize(mipLevel, this->m_header.m_width, this->m_header.m_height, format));
        this->Unlock(mipLevel);
    }
    for (; i < levelCount; ++i) {
        images[i].m_mip[0] = nullptr;
    }

    return 1;
}

// VERIFY: 282eeba2 manual
// OFFSET: 0x006AFCE0
int32_t CBLPFile::Lock2(const char* fileName, PIXEL_FORMAT format, uint32_t mipLevel, uint8_t* data, uint32_t& stride) {
    if (!this->m_inMemoryImage) {
        DebugValidate("m_inMemoryImage");
        SErrSetLastError(STORM_ERROR_INVALID_PARAMETER);
        return 0;
    }

    if (!this->IsValidMip(mipLevel)) {
        return 0;
    }

    uint8_t* image = static_cast<uint8_t*>(this->m_inMemoryImage) + this->m_header.m_mipOffsets[mipLevel];
    uint32_t imageSize = this->m_header.m_mipSizes[mipLevel];

    if (!imageSize) {
        return 0;
    }

    switch (this->m_header.m_colorEncoding) {
        case COLOR_JPEG:
            DebugLog("%s: JPEG decompresion not enabled", fileName);
            return 0;

        case COLOR_PAL: {
            uint32_t size;
            int32_t result = this->GetFormatSize(format, mipLevel, &size, &stride);

            if (result) {
                result = this->DecompPalDither(format, mipLevel, data, image);
            }

            return result;
        }

        case COLOR_DXT: {
            switch (format) {
                case PIXEL_DXT1:
                case PIXEL_DXT3:
                case PIXEL_DXT5:
                    if (format != this->m_header.m_preferredFormat) return 0;
                    // Several levels may share a larger source block. Each
                    // destination has space for just the current mip.
                    memcpy(data, image, CalcLevelSize(mipLevel, m_header.m_width, m_header.m_height, format));
                    return 1;

                case PIXEL_ARGB8888:
                case PIXEL_ARGB1555:
                case PIXEL_ARGB4444:
                case PIXEL_RGB565: {
                    uint32_t width = this->Width(mipLevel);
                    uint32_t height = this->Height(mipLevel);
                    BlitFormat inFormat = GetBlitFormat(static_cast<PIXEL_FORMAT>(this->m_header.m_preferredFormat));
                    BlitFormat outFormat = GetBlitFormat(format);
                    C2iVector blitSize = { static_cast<int32_t>(width), static_cast<int32_t>(this->Height(mipLevel)) };

                    if (inFormat == BlitFormat_Unknown) {
                        DebugLog("%s: unsupported DXT preferred format %d", fileName, this->m_header.m_preferredFormat);
                        return 0;
                    }

                    return Blit(blitSize, BlitAlpha_0, image, CalcRowStride(inFormat, width, height), inFormat, data, CalcRowStride(outFormat, width, height), outFormat);
                }

                case PIXEL_ARGB2565:
                    DebugLog("%s: component texture saved as DXT compressed", fileName);
                    return 0;

                default:
                    DebugLog("%s: tried to decompress a DXT texture into pixel format %d", fileName, format);
                    return 0;
            }
        }

        case COLOR_RAW: {
            const uint32_t width = this->Width(mipLevel);
            const uint32_t height = this->Height(mipLevel);
            uint32_t size;
            if (!this->GetFormatSize(format, mipLevel, &size, &stride)) return 0;
            const C2iVector dimensions = { static_cast<int32_t>(width), static_cast<int32_t>(height) };
            return Blit(dimensions, BlitAlpha_0, image, width * 4, BlitFormat_Argb8888, data, stride, GetBlitFormat(format));
        }

        default:
            DebugLog("%s: unsupported image format", fileName);
            return 0;
    }
}

// VERIFY: 8d2086fa manual
// OFFSET: 0x006AFF10
int32_t CBLPFile::Open(const char* fileName, int32_t flags) {
    if (!fileName) {
        DebugValidate("filename");
        SErrSetLastError(STORM_ERROR_INVALID_PARAMETER);
        return 0;
    }

    this->Close();

    SFileImpl* file;
    if (!SFile::OpenEx(nullptr, fileName, flags != 0, &file)) {
        return 0;
    }

    uint32_t high = 0;
    const uint32_t size = SFileGetFileSize(file, &high);
    if (high || !size || size > (512u << 20)) {
        SFileCloseFile(file);
        return 0;
    }
    s_blpFileLoadBuffer.SetCount(size);
    uint32_t bytesRead = 0;
    const bool read = SFileReadFile(file, s_blpFileLoadBuffer.Ptr(), size, &bytesRead, nullptr, 0);
    SFileCloseFile(file);

    return read && bytesRead == size && this->Source(s_blpFileLoadBuffer.Ptr(), bytesRead);
}

// VERIFY: 3d8e87b0 manual
// OFFSET: 0x006AFFD0
int32_t CBLPFile::LockChain2(const char* fileName, PIXEL_FORMAT format, MipBits*& images, uint32_t mipLevel, int32_t inPlace) {
    if (!this->m_inMemoryImage || !this->IsValidMip(mipLevel)) {
        return 0;
    }

    const uint32_t levelCount = CalcLevelCount(this->Width(mipLevel), this->Height(mipLevel));
    if (!images) {
        images = MippedImgAllocA(format, this->Width(mipLevel), this->Height(mipLevel), __FILE__, __LINE__);

        if (!images) {
            return 0;
        }
    } else {
        const bool nativeFormat =
            (m_header.m_colorEncoding == COLOR_DXT && format == m_header.m_preferredFormat) ||
            (m_header.m_colorEncoding == COLOR_RAW && format == PIXEL_ARGB8888);
        if (inPlace && nativeFormat) {
            // images[0] is mipLevel: read file slots from mipLevel onwards and null any trailing slots.
            uint32_t i = 0;

            for (; i < levelCount && mipLevel + i < this->m_numLevels; i++) {
                images[i].m_mip[0] = reinterpret_cast<C4Pixel*>(static_cast<uint8_t*>(this->m_inMemoryImage) + this->m_header.m_mipOffsets[mipLevel + i]);
            }

            for (; i < levelCount; i++) {
                images[i].m_mip[0] = nullptr;
            }

            this->m_inMemoryImage = nullptr;
            return 1;
        }

        MippedImgSet(format, this->Width(mipLevel), this->Height(mipLevel), images);
    }

    uint32_t i = 0;
    for (; i < levelCount && mipLevel < this->m_numLevels; i++, mipLevel++) {
        uint32_t stride;

        if (!this->Lock2(fileName, format, mipLevel, reinterpret_cast<uint8_t*>(images[i].m_mip[0]), stride)) {
            return 0;
        }
    }
    for (; i < levelCount; ++i) {
        images[i].m_mip[0] = nullptr;
    }

    this->m_inMemoryImage = nullptr;

    return 1;
}
