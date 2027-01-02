#include <cstdint>
#include "Engine/Source/Images/MippedImg.h"
#include "Engine/Source/Services/Types.h"
#include "Engine/Source/Storm/H/storm.h"

// VERIFY: 0827e897 auto
// OFFSET: 0x006AB5C0
uint32_t GetBitDepth(uint32_t format) {
    switch (format) {
        case PIXEL_DXT1:
            return 4;

        case PIXEL_DXT3:
        case PIXEL_A8:
        case PIXEL_DXT5:
            return 8;

        case PIXEL_ARGB8888:
            return 32;

        case PIXEL_ARGB1555:
        case PIXEL_ARGB4444:
        case PIXEL_RGB565:
            return 16;

        default:
            return 0;
    }
}

// VERIFY: d9c6552e auto
// OFFSET: 0x006AB620
uint32_t CalcLevelSize(uint32_t level, uint32_t width, uint32_t height, uint32_t format) {
    uint32_t levelWidth = width >> level ? width >> level : 1;
    uint32_t levelHeight = height >> level ? height >> level : 1;

    if (format == PIXEL_DXT1 || format == PIXEL_DXT3 || format == PIXEL_DXT5) {
        // Each DXT face occupies whole 4x4 blocks, including partial edges.
        const uint32_t faces = levelWidth == 6 * levelHeight ? 6 : 1;
        const uint32_t blocksX = (levelWidth / faces + 3) / 4;
        const uint32_t blocksY = (levelHeight + 3) / 4;
        return faces * blocksX * blocksY * (format == PIXEL_DXT1 ? 8 : 16);
    }

    if (format == PIXEL_ARGB2565) {
        uint32_t pixels = levelHeight * levelWidth;
        uint32_t alphaBytes = (pixels + 3) / 4;
        return alphaBytes + 2 * pixels;
    }

    return static_cast<uint32_t>((uint64_t(levelHeight) * levelWidth * GetBitDepth(format)) >> 3);
}

// VERIFY: 2fcca72c auto
// OFFSET: 0x006AB6C0
uint32_t CalcLevelOffset(uint32_t level, uint32_t width, uint32_t height, uint32_t format) {
    uint32_t offset = 0;

    for (uint32_t i = 0; i < level; i++) {
        offset += CalcLevelSize(i, width, height, format);
    }

    return offset;
}

// VERIFY: 0476dbda manual
// OFFSET: 0x006AB700
uint32_t CalcLevelCount(uint32_t width, uint32_t height) {
    uint32_t levels = 1;

    if (width == 6 * height) {
        width /= 6;
    }

    while (width > 1 || height > 1) {
        levels++;
        width = width >> 1 ? width >> 1 : 1;
        height = height >> 1 ? height >> 1 : 1;
    }

    return levels;
}

// VERIFY: 83096a95 auto
// OFFSET: 0x006AB760
MipBits* MippedImgAllocA(uint32_t format, uint32_t width, uint32_t height, const char* fileName, int32_t lineNumber) {
    uint32_t levelCount = CalcLevelCount(width, height);
    MipBits* images = static_cast<MipBits*>(SMemAlloc(CalcLevelOffset(levelCount, width, height, format) + levelCount * sizeof(MipBits) + 16, fileName, lineNumber, 0));

    uintptr_t offset = ((reinterpret_cast<uintptr_t>(&images[levelCount]) + 15) & ~static_cast<uintptr_t>(15)) - reinterpret_cast<uintptr_t>(images);

    for (uint32_t i = 0; i < levelCount; i++) {
        images[i].m_mip[0] = reinterpret_cast<C4Pixel*>(reinterpret_cast<uint8_t*>(images) + offset);
        offset += CalcLevelSize(i, width, height, format);
    }

    return images;
}

// VERIFY: d52a4d8d auto
// OFFSET: 0x006AB7E0
uint32_t MippedImgCalcSize(uint32_t format, uint32_t width, uint32_t height) {
    uint32_t levelCount = CalcLevelCount(width, height);
    return CalcLevelOffset(levelCount, width, height, format) + levelCount * sizeof(MipBits);
}

// VERIFY: 311166eb manual
// OFFSET: 0x006AB810
void MippedImgSet(uint32_t format, uint32_t width, uint32_t height, MipBits* images) {
    uint32_t levelCount = CalcLevelCount(width, height);
    uint32_t offset = 0;

    for (uint32_t i = 0; i < levelCount; i++) {
        images[i].m_mip[0] = reinterpret_cast<C4Pixel*>(reinterpret_cast<uint8_t*>(&images[levelCount]) + offset);
        offset += CalcLevelSize(i, width, height, format);
    }
}

#ifdef WOWDECOMP_ARCH_64
#include <array>

static constexpr std::array<uint64_t, 1021> BuildAlphaRecip1020() {
    std::array<uint64_t, 1021> table{};
    table[0] = 0;
    for (uint32_t d = 1; d <= 1020; d++) {
        table[d] = ((1ULL << 32) / d) + (d > 1 ? 1ULL : 0ULL);
    }
    return table;
}
#endif

// VERIFY: aa44b82f manual
// OFFSET: 0x006AB860
void FullShrink(C4Pixel* dest, uint32_t destWidth, uint32_t destHeight, C4Pixel* source, uint32_t sourceWidth, uint32_t sourceHeight) {
    uint32_t xRatio = sourceWidth / destWidth;
    uint32_t yRatio = sourceHeight / destHeight;

#ifdef WOWDECOMP_ARCH_64
    if (xRatio == 2 && yRatio == 2) {
        static constexpr auto kRecip = BuildAlphaRecip1020();
        const C4Pixel* row0 = source;
        const C4Pixel* row1 = source + sourceWidth;

        for (uint32_t y = 0; y < destHeight; y++) {
            for (uint32_t x = 0; x < destWidth; x++) {
                const C4Pixel p0 = row0[x * 2];
                const C4Pixel p1 = row0[x * 2 + 1];
                const C4Pixel p2 = row1[x * 2];
                const C4Pixel p3 = row1[x * 2 + 1];

                const uint32_t alpha = p0.m_a + p1.m_a + p2.m_a + p3.m_a;
                C4Pixel result;

                if (alpha) {
                    const uint64_t recip = kRecip[alpha];
                    const uint32_t wR = p0.m_a * p0.m_r + p1.m_a * p1.m_r + p2.m_a * p2.m_r + p3.m_a * p3.m_r;
                    const uint32_t wG = p0.m_a * p0.m_g + p1.m_a * p1.m_g + p2.m_a * p2.m_g + p3.m_a * p3.m_g;
                    const uint32_t wB = p0.m_a * p0.m_b + p1.m_a * p1.m_b + p2.m_a * p2.m_b + p3.m_a * p3.m_b;
                    result.m_r = static_cast<uint8_t>((static_cast<uint64_t>(wR) * recip) >> 32);
                    result.m_g = static_cast<uint8_t>((static_cast<uint64_t>(wG) * recip) >> 32);
                    result.m_b = static_cast<uint8_t>((static_cast<uint64_t>(wB) * recip) >> 32);
                } else {
                    result.m_r = static_cast<uint8_t>((p0.m_r + p1.m_r + p2.m_r + p3.m_r) >> 2);
                    result.m_g = static_cast<uint8_t>((p0.m_g + p1.m_g + p2.m_g + p3.m_g) >> 2);
                    result.m_b = static_cast<uint8_t>((p0.m_b + p1.m_b + p2.m_b + p3.m_b) >> 2);
                }

                result.m_a = static_cast<uint8_t>(alpha >> 2);
                *dest++ = result;
            }

            row0 += sourceWidth * 2;
            row1 += sourceWidth * 2;
        }
        return;
    }
#endif

    for (uint32_t y = 0; y < destHeight; y++) {
        for (uint32_t x = 0; x < destWidth; x++) {
            int64_t weightedB = 0;
            int64_t weightedG = 0;
            int64_t weightedR = 0;
            int64_t alpha = 0;
            int64_t b = 0;
            int64_t g = 0;
            int64_t r = 0;
            int64_t count = 0;
            C4Pixel* row = source;

            for (uint32_t j = 0; j < yRatio; j++) {
                C4Pixel* pixel = row;

                for (uint32_t i = 0; i < xRatio; i++) {
                    alpha += pixel->m_a;
                    weightedR += pixel->m_a * pixel->m_r;
                    weightedG += pixel->m_a * pixel->m_g;
                    weightedB += pixel->m_a * pixel->m_b;
                    count++;
                    r += pixel->m_r;
                    g += pixel->m_g;
                    b += pixel->m_b;
                    pixel++;
                }

                row += sourceWidth;
            }

            C4Pixel result;

            if (alpha) {
                result.m_r = static_cast<uint8_t>(weightedR / alpha);
                result.m_g = static_cast<uint8_t>(weightedG / alpha);
                result.m_b = static_cast<uint8_t>(weightedB / alpha);
            } else {
                result.m_r = static_cast<uint8_t>(r / count);
                result.m_g = static_cast<uint8_t>(g / count);
                result.m_b = static_cast<uint8_t>(b / count);
            }

            result.m_a = static_cast<uint8_t>(alpha / (xRatio * yRatio));
            *dest++ = result;
            source += xRatio;
        }

        source += sourceWidth * (yRatio - 1);
    }
}
