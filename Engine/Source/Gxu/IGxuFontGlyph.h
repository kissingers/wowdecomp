#ifndef ENGINE_SOURCE_GXU_IGXUFONTGLYPH_H
#define ENGINE_SOURCE_GXU_IGXUFONTGLYPH_H

#include <cstddef>
#include <cstdint>
#include <freetype/freetype.h>

struct GLYPHBITMAPDATA;

bool IGxuFontGlyphGetAdvance(FT_Face face, uint32_t pixelSize, uint32_t code, int32_t monochrome, bool highResolution, float* advance);
bool IGxuFontGlyphRenderGlyph(FT_Face face, uint32_t pixelSize, uint32_t code, uint32_t baseline, GLYPHBITMAPDATA* dataPtr, int32_t monochrome, uint32_t padding, bool highResolution);

#endif
