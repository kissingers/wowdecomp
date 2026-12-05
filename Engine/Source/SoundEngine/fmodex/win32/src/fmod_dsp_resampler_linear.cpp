#include "fmod_settings.h"

#include "fmod_dsp_resampler_linear.h"
#include "fmod_os_misc.h"

#define OO4GIG (1.0f / 4294967296.0f)

#ifdef FMOD_SUPPORT_SIMD
#if defined(PLATFORM_WINDOWS64)
#include <emmintrin.h>

extern "C"
{
    void FMOD_Resampler_Linear_PCM16_Mono(float *out, int outlength, void *src, FMOD_UINT64P *position, FMOD_SINT64P *speed)
    {
        const signed short *inptr = static_cast<const signed short *>(src);
        FMOD_UINT64P pos;
        pos.mValue = position->mValue;
        const FMOD_UINT64 spd = static_cast<FMOD_UINT64>(speed->mValue);

        const float scale = 1.0f / 32768.0f;
        const __m128 vScale = _mm_set1_ps(scale);
        const __m128 vOo4G  = _mm_set1_ps(OO4GIG);
        const __m128 vOne   = _mm_set1_ps(1.0f);

        int len = outlength >> 2;
        while (len--)
        {
            const unsigned int hi0 = pos.mHi; const unsigned int lo0 = pos.mLo; pos.mValue += spd;
            const unsigned int hi1 = pos.mHi; const unsigned int lo1 = pos.mLo; pos.mValue += spd;
            const unsigned int hi2 = pos.mHi; const unsigned int lo2 = pos.mLo; pos.mValue += spd;
            const unsigned int hi3 = pos.mHi; const unsigned int lo3 = pos.mLo; pos.mValue += spd;

            const __m128 va = _mm_cvtepi32_ps(_mm_set_epi32(inptr[hi3 + 0], inptr[hi2 + 0], inptr[hi1 + 0], inptr[hi0 + 0]));
            const __m128 vb = _mm_cvtepi32_ps(_mm_set_epi32(inptr[hi3 + 1], inptr[hi2 + 1], inptr[hi1 + 1], inptr[hi0 + 1]));
            const __m128 vf = _mm_mul_ps(_mm_set_ps(static_cast<float>(lo3), static_cast<float>(lo2), static_cast<float>(lo1), static_cast<float>(lo0)), vOo4G);

            const __m128 res = _mm_mul_ps(_mm_add_ps(_mm_mul_ps(va, _mm_sub_ps(vOne, vf)), _mm_mul_ps(vb, vf)), vScale);
            _mm_storeu_ps(out, res);
            out += 4;
        }

        int rem = outlength & 3;
        while (rem--)
        {
            float f = static_cast<float>(pos.mLo) * OO4GIG;
            float a = static_cast<float>(inptr[pos.mHi + 0]) * scale;
            float b = static_cast<float>(inptr[pos.mHi + 1]) * scale;
            *out++ = (a * (1.0f - f)) + (b * f);
            pos.mValue += spd;
        }

        position->mValue = pos.mValue;
    }

    void FMOD_Resampler_Linear_PCM16_Stereo(float *out, int outlength, void *src, FMOD_UINT64P *position, FMOD_SINT64P *speed)
    {
        const signed short *inptr = static_cast<const signed short *>(src);
        FMOD_UINT64P pos;
        pos.mValue = position->mValue;
        const FMOD_UINT64 spd = static_cast<FMOD_UINT64>(speed->mValue);

        const __m128  vScale = _mm_set1_ps(1.0f / 32768.0f);
        const __m128i zero   = _mm_setzero_si128();

        while (outlength--)
        {
            const float f = static_cast<float>(pos.mLo) * OO4GIG;
            const __m128i raw  = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(&inptr[pos.mHi * 2]));
            const __m128i sign = _mm_cmplt_epi16(raw, zero);
            const __m128  fl   = _mm_cvtepi32_ps(_mm_unpacklo_epi16(raw, sign)); // [l_a, r_a, l_b, r_b]
            const __m128  pb   = _mm_movehl_ps(fl, fl);
            const __m128  lerp = _mm_add_ps(_mm_mul_ps(fl, _mm_set1_ps(1.0f - f)), _mm_mul_ps(pb, _mm_set1_ps(f)));
            const __m128  res  = _mm_mul_ps(lerp, vScale);
            _mm_storel_pi(reinterpret_cast<__m64 *>(out), res);
            out += 2;
            pos.mValue += spd;
        }

        position->mValue = pos.mValue;
    }
}
#else
extern "C"
{
    void FMOD_Resampler_Linear_PCM16_Mono(float *out, int outlength, void *src, FMOD_UINT64P *position, FMOD_SINT64P *speed);
    void FMOD_Resampler_Linear_PCM16_Stereo(float *out, int outlength, void *src, FMOD_UINT64P *position, FMOD_SINT64P *speed);
}
#endif
#endif

/*
[
	[DESCRIPTION]

	[PARAMETERS]
 
	[RETURN_VALUE]
    FMOD_OK

	[REMARKS]

    [PLATFORMS]
    Win32, Win64, Linux, Macintosh, XBox, PlayStation 2, GameCube

	[SEE_ALSO]
]
*/
// VERIFY: a00f045a manual
// OFFSET: 0x0093E470
void FMOD_Resampler_Linear(float *out, int outlength, void *src, FMOD_SOUND_FORMAT srcformat, FMOD_UINT64P *position, FMOD_SINT64P *speed, int channels)
{
    float scale = 1.0f;
    bool  supportssimd;

    supportssimd = FMOD_OS_SupportsSIMD();

#if defined(PLATFORM_WINDOWS64)
    if (srcformat == FMOD_SOUND_FORMAT_PCM16 && supportssimd && (channels == 1 || channels == 2))
    {
        if (channels == 1)
        {
            FMOD_Resampler_Linear_PCM16_Mono(out, outlength, src, position, speed);
        }
        else
        {
            FMOD_Resampler_Linear_PCM16_Stereo(out, outlength, src, position, speed);
        }
        return;
    }
    FMOD_UINT64P pos;
    pos.mValue = position->mValue;
    const FMOD_UINT64 spd = static_cast<FMOD_UINT64>(speed->mValue);
    FMOD_UINT64P * const origPosPtr = position;
    position = &pos;
    FMOD_SINT64P spdLocal;
    spdLocal.mValue = static_cast<FMOD_SINT64>(spd);
    speed = &spdLocal;
#endif
    
    switch (srcformat)
    {
        /*
            8 BIT
        */
        case FMOD_SOUND_FORMAT_PCM8:
        {
            signed char *inptr = (signed char *)src;

            scale /= (float)(1<<7);

            if (channels == 1)
            {
                float f;
                float a, b, r1,r2,r3,r4;
                int len;

                len = outlength >> 2;
                while (len)
                {
                    f = (float)position->mLo * OO4GIG;
                    a = (float)inptr[position->mHi + 0] * scale;
                    b = (float)inptr[position->mHi + 1] * scale;
                    r1 = (a * (1.0f - f)) + (b * f);
                    position->mValue += speed->mValue;

                    f = (float)position->mLo * OO4GIG;
                    a = (float)inptr[position->mHi + 0] * scale;
                    b = (float)inptr[position->mHi + 1] * scale;
                    r2 = (a * (1.0f - f)) + (b * f);
                    position->mValue += speed->mValue;

                    f = (float)position->mLo * OO4GIG;
                    a = (float)inptr[position->mHi + 0] * scale;
                    b = (float)inptr[position->mHi + 1] * scale;
                    r3 = (a * (1.0f - f)) + (b * f);
                    position->mValue += speed->mValue;

                    f = (float)position->mLo * OO4GIG;
                    a = (float)inptr[position->mHi + 0] * scale;
                    b = (float)inptr[position->mHi + 1] * scale;
                    r4 = (a * (1.0f - f)) + (b * f);
                    position->mValue += speed->mValue;

                    out[0] = r1;
                    out[1] = r2;
                    out[2] = r3;
                    out[3] = r4;
                    len--;
                    out+=4;
                } 

                len = outlength & 3;
                while (len)
                {
                    f = position->mLo * OO4GIG;
                    a = (float)inptr[position->mHi + 0] * scale;
                    b = (float)inptr[position->mHi + 1] * scale;
                    r1 = (a * (1.0f - f)) + (b * f);

                    *out++ = r1;

                    position->mValue += speed->mValue;
                    len--;
                } 
            }
            else if (channels == 2)
            {
                float f;
                float l_a,l_b, l_r1,l_r2,l_r3,l_r4;
                float r_a,r_b, r_r1,r_r2,r_r3,r_r4;
                int len;

                len = outlength >> 2;
                while (len)
                {
                    f = (float)position->mLo * OO4GIG;
                    l_a = (float)inptr[position->mHi * 2 + 0] * scale;
                    l_b = (float)inptr[position->mHi * 2 + 2] * scale;
                    r_a = (float)inptr[position->mHi * 2 + 1] * scale;
                    r_b = (float)inptr[position->mHi * 2 + 3] * scale;
                    l_r1 = (l_a * (1.0f - f)) + (l_b * f);
                    r_r1 = (r_a * (1.0f - f)) + (r_b * f);
                    position->mValue += speed->mValue;

                    f = (float)position->mLo * OO4GIG;
                    l_a = (float)inptr[position->mHi * 2 + 0] * scale;
                    l_b = (float)inptr[position->mHi * 2 + 2] * scale;
                    r_a = (float)inptr[position->mHi * 2 + 1] * scale;
                    r_b = (float)inptr[position->mHi * 2 + 3] * scale;
                    l_r2 = (l_a * (1.0f - f)) + (l_b * f);
                    r_r2 = (r_a * (1.0f - f)) + (r_b * f);
                    position->mValue += speed->mValue;

                    f = (float)position->mLo * OO4GIG;
                    l_a = (float)inptr[position->mHi * 2 + 0] * scale;
                    l_b = (float)inptr[position->mHi * 2 + 2] * scale;
                    r_a = (float)inptr[position->mHi * 2 + 1] * scale;
                    r_b = (float)inptr[position->mHi * 2 + 3] * scale;
                    l_r3 = (l_a * (1.0f - f)) + (l_b * f);
                    r_r3 = (r_a * (1.0f - f)) + (r_b * f);
                    position->mValue += speed->mValue;

                    f = (float)position->mLo * OO4GIG;
                    l_a = (float)inptr[position->mHi * 2 + 0] * scale;
                    l_b = (float)inptr[position->mHi * 2 + 2] * scale;
                    r_a = (float)inptr[position->mHi * 2 + 1] * scale;
                    r_b = (float)inptr[position->mHi * 2 + 3] * scale;
                    l_r4 = (l_a * (1.0f - f)) + (l_b * f);
                    r_r4 = (r_a * (1.0f - f)) + (r_b * f);
                    position->mValue += speed->mValue;

                    out[0] = l_r1;
                    out[1] = r_r1;
                    out[2] = l_r2;
                    out[3] = r_r2;
                    out[4] = l_r3;
                    out[5] = r_r3;
                    out[6] = l_r4;
                    out[7] = r_r4;

                    len--;
                    out+=8;
                } 

                len = outlength & 3;
                while (len)
                {
                    f = position->mLo * OO4GIG;
                    l_a = (float)inptr[position->mHi * 2 + 0] * scale;
                    l_b = (float)inptr[position->mHi * 2 + 2] * scale;
                    r_a = (float)inptr[position->mHi * 2 + 1] * scale;
                    r_b = (float)inptr[position->mHi * 2 + 3] * scale;
                    l_r1 = (l_a * (1.0f - f)) + (l_b * f);
                    r_r1 = (r_a * (1.0f - f)) + (r_b * f);

                    *out++ = l_r1;
                    *out++ = r_r1;

                    position->mValue += speed->mValue;
                    len--;
                } 
            }
            else
            {
                while (outlength)
                {
                    int count;
                    float f = position->mLo * OO4GIG;

                    for (count = 0; count < channels; count++)
                    {
                        float p0 = (float)inptr[((position->mHi + 0) * channels) + count] * scale;
                        float p1 = (float)inptr[((position->mHi + 1) * channels) + count] * scale;
                        float r;

                        r = (p0 * (1.0f - f)) + (p1 * f);
                        *out++ = r;
                    }
                    position->mValue += speed->mValue;
                    outlength--;
                } 
            }
            break;
        }

        /*
            16 BIT
        */
        case FMOD_SOUND_FORMAT_PCM16:
        {
            signed short *inptr = (signed short *)src;

            if (channels == 1)
            {
                #ifdef FMOD_SUPPORT_SIMD
                if (supportssimd)
                {
                    FMOD_Resampler_Linear_PCM16_Mono(out, outlength, src, position, speed);
                }
                else
                #endif
                {
                    float f;
                    float a, b, r1,r2,r3,r4;
                    int len;

                    scale /= (float)(1<<15);
                    len = outlength >> 2;
                    while (len)
                    {
                        f = (float)position->mLo * OO4GIG;
                        a = (float)inptr[position->mHi + 0] * scale;
                        b = (float)inptr[position->mHi + 1] * scale;
                        r1 = (a * (1.0f - f)) + (b * f);
                        position->mValue += speed->mValue;

                        f = (float)position->mLo * OO4GIG;
                        a = (float)inptr[position->mHi + 0] * scale;
                        b = (float)inptr[position->mHi + 1] * scale;
                        r2 = (a * (1.0f - f)) + (b * f);
                        position->mValue += speed->mValue;

                        f = (float)position->mLo * OO4GIG;
                        a = (float)inptr[position->mHi + 0] * scale;
                        b = (float)inptr[position->mHi + 1] * scale;
                        r3 = (a * (1.0f - f)) + (b * f);
                        position->mValue += speed->mValue;

                        f = (float)position->mLo * OO4GIG;
                        a = (float)inptr[position->mHi + 0] * scale;
                        b = (float)inptr[position->mHi + 1] * scale;
                        r4 = (a * (1.0f - f)) + (b * f);
                        position->mValue += speed->mValue;

                        out[0] = r1;
                        out[1] = r2;
                        out[2] = r3;
                        out[3] = r4;
                        len--;
                        out+=4;
                    } 

                    len = outlength & 3;
                    while (len)
                    {
                        f = position->mLo * OO4GIG;
                        a = (float)inptr[position->mHi + 0] * scale;
                        b = (float)inptr[position->mHi + 1] * scale;
                        r1 = (a * (1.0f - f)) + (b * f);

                        *out++ = r1;

                        position->mValue += speed->mValue;
                        len--;
                    }
                }
            }
            else if (channels == 2)
            {
                #ifdef FMOD_SUPPORT_SIMD
                if (supportssimd)
                {
                    FMOD_Resampler_Linear_PCM16_Stereo(out, outlength, src, position, speed);
                }
                else
                #endif
                {
                    float f;
                    float l_a,l_b, l_r1,l_r2,l_r3,l_r4;
                    float r_a,r_b, r_r1,r_r2,r_r3,r_r4;
                    int len;

                    scale /= (float)(1<<15);
                    len = outlength >> 2;

                    while (len)
                    {
                        f = (float)position->mLo * OO4GIG;
                        l_a = (float)inptr[position->mHi * 2 + 0] * scale;
                        l_b = (float)inptr[position->mHi * 2 + 2] * scale;
                        r_a = (float)inptr[position->mHi * 2 + 1] * scale;
                        r_b = (float)inptr[position->mHi * 2 + 3] * scale;
                        l_r1 = (l_a * (1.0f - f)) + (l_b * f);
                        r_r1 = (r_a * (1.0f - f)) + (r_b * f);
                        position->mValue += speed->mValue;

                        f = (float)position->mLo * OO4GIG;
                        l_a = (float)inptr[position->mHi * 2 + 0] * scale;
                        l_b = (float)inptr[position->mHi * 2 + 2] * scale;
                        r_a = (float)inptr[position->mHi * 2 + 1] * scale;
                        r_b = (float)inptr[position->mHi * 2 + 3] * scale;
                        l_r2 = (l_a * (1.0f - f)) + (l_b * f);
                        r_r2 = (r_a * (1.0f - f)) + (r_b * f);
                        position->mValue += speed->mValue;

                        f = (float)position->mLo * OO4GIG;
                        l_a = (float)inptr[position->mHi * 2 + 0] * scale;
                        l_b = (float)inptr[position->mHi * 2 + 2] * scale;
                        r_a = (float)inptr[position->mHi * 2 + 1] * scale;
                        r_b = (float)inptr[position->mHi * 2 + 3] * scale;
                        l_r3 = (l_a * (1.0f - f)) + (l_b * f);
                        r_r3 = (r_a * (1.0f - f)) + (r_b * f);
                        position->mValue += speed->mValue;

                        f = (float)position->mLo * OO4GIG;
                        l_a = (float)inptr[position->mHi * 2 + 0] * scale;
                        l_b = (float)inptr[position->mHi * 2 + 2] * scale;
                        r_a = (float)inptr[position->mHi * 2 + 1] * scale;
                        r_b = (float)inptr[position->mHi * 2 + 3] * scale;
                        l_r4 = (l_a * (1.0f - f)) + (l_b * f);
                        r_r4 = (r_a * (1.0f - f)) + (r_b * f);
                        position->mValue += speed->mValue;

                        out[0] = l_r1;
                        out[1] = r_r1;
                        out[2] = l_r2;
                        out[3] = r_r2;
                        out[4] = l_r3;
                        out[5] = r_r3;
                        out[6] = l_r4;
                        out[7] = r_r4;
                        len--;
                        out+=8;
                    } 

                    len = outlength & 3;
                    while (len)
                    {
                        f = position->mLo * OO4GIG;
                        l_a = (float)inptr[position->mHi * 2 + 0] * scale;
                        l_b = (float)inptr[position->mHi * 2 + 2] * scale;
                        r_a = (float)inptr[position->mHi * 2 + 1] * scale;
                        r_b = (float)inptr[position->mHi * 2 + 3] * scale;
                        l_r1 = (l_a * (1.0f - f)) + (l_b * f);
                        r_r1 = (r_a * (1.0f - f)) + (r_b * f);

                        out[0] = l_r1;
                        out[1] = r_r1;

                        position->mValue += speed->mValue;
                        len--;
                        out+=2;
                    } 
                }
            }
            else
            {
                scale /= (float)(1<<15);

                while (outlength)
                {
                    int count;
                    float f = position->mLo * OO4GIG;

                    for (count = 0; count < channels; count++)
                    {
                        float p0 = (float)inptr[((position->mHi + 0) * channels) + count] * scale;
                        float p1 = (float)inptr[((position->mHi + 1) * channels) + count] * scale;
                        float r;

                        r = (p0 * (1.0f - f)) + (p1 * f);
                        *out++ = r;
                    }
                    position->mValue += speed->mValue;
                    outlength--;
                } 
            }
            break;
        }

        /*
            24 BIT
        */
        case FMOD_SOUND_FORMAT_PCM24:
        {
            FMOD_INT24 *inptr = (FMOD_INT24 *)src;

            scale /= (float)(1<<23);

            if (channels == 1)
            {
                while (outlength)
                {
                    int count;
                    float r;
                    float f = position->mLo * OO4GIG;

                    for (count = 0; count < channels; count++)
                    {
                        FMOD_INT24 *s0 = &inptr[position->mHi + 0];
                        FMOD_INT24 *s1 = &inptr[position->mHi + 1];
                        float  p0 = (float)((int)(((unsigned int)s0->val[0] <<  8) | ((unsigned int)s0->val[1] << 16) | ((unsigned int)s0->val[2] << 24)) >> 8) * scale;
                        float  p1 = (float)((int)(((unsigned int)s1->val[0] <<  8) | ((unsigned int)s1->val[1] << 16) | ((unsigned int)s1->val[2] << 24)) >> 8) * scale;

                        r = (p0 * (1.0f - f)) + (p1 * f);

                        *out++ = r;
                    }
                    position->mValue += speed->mValue;
                    outlength--;
                } 
            }
            else
            {
                while (outlength)
                {
                    int count;
                    float r;
                    float f = position->mLo * OO4GIG;

                    for (count = 0; count < channels; count++)
                    {
                        FMOD_INT24 *s0 = &inptr[((position->mHi + 0) * channels) + count];
                        FMOD_INT24 *s1 = &inptr[((position->mHi + 1) * channels) + count];
                        float  p0 = (float)((int)(((unsigned int)s0->val[0] <<  8) | ((unsigned int)s0->val[1] << 16) | ((unsigned int)s0->val[2] << 24)) >> 8) * scale;
                        float  p1 = (float)((int)(((unsigned int)s1->val[0] <<  8) | ((unsigned int)s1->val[1] << 16) | ((unsigned int)s1->val[2] << 24)) >> 8) * scale;

                        r = (p0 * (1.0f - f)) + (p1 * f);

                        *out++ = r;
                    }
                    position->mValue += speed->mValue;
                    outlength--;
                } 
            }
            break;
        }

        /*
            32 BIT
        */
        case FMOD_SOUND_FORMAT_PCM32:
        {
            signed int *inptr = (signed int *)src;

            scale /= (float)(1<<31);

            if (channels == 1)
            {
                float f;
                float a, b, r1,r2,r3,r4;
                int len;

                len = outlength >> 2;
                while (len)
                {
                    f = (float)position->mLo * OO4GIG;
                    a = (float)inptr[position->mHi + 0] * scale;
                    b = (float)inptr[position->mHi + 1] * scale;
                    r1 = (a * (1.0f - f)) + (b * f);
                    position->mValue += speed->mValue;

                    f = (float)position->mLo * OO4GIG;
                    a = (float)inptr[position->mHi + 0] * scale;
                    b = (float)inptr[position->mHi + 1] * scale;
                    r2 = (a * (1.0f - f)) + (b * f);
                    position->mValue += speed->mValue;

                    f = (float)position->mLo * OO4GIG;
                    a = (float)inptr[position->mHi + 0] * scale;
                    b = (float)inptr[position->mHi + 1] * scale;
                    r3 = (a * (1.0f - f)) + (b * f);
                    position->mValue += speed->mValue;

                    f = (float)position->mLo * OO4GIG;
                    a = (float)inptr[position->mHi + 0] * scale;
                    b = (float)inptr[position->mHi + 1] * scale;
                    r4 = (a * (1.0f - f)) + (b * f);
                    position->mValue += speed->mValue;

                    out[0] = r1;
                    out[1] = r2;
                    out[2] = r3;
                    out[3] = r4;
                    len--;
                    out+=4;
                } 

                len = outlength & 3;
                while (len)
                {
                    f = position->mLo * OO4GIG;
                    a = (float)inptr[position->mHi + 0] * scale;
                    b = (float)inptr[position->mHi + 1] * scale;
                    r1 = (a * (1.0f - f)) + (b * f);

                    *out++ = r1;

                    position->mValue += speed->mValue;
                    len--;
                } 
            }
            else
            {
                while (outlength)
                {
                    int count;
                    float f = position->mLo * OO4GIG;

                    for (count = 0; count < channels; count++)
                    {
                        float p0 = (float)inptr[((position->mHi + 0) * channels) + count] * scale;
                        float p1 = (float)inptr[((position->mHi + 1) * channels) + count] * scale;
                        float r;

                        r = (p0 * (1.0f - f)) + (p1 * f);
                        *out++ = r;
                    }
                    position->mValue += speed->mValue;
                    outlength--;
                } 
            }
            break;
        }

        /*
            FLOATING POINT.
        */
        case FMOD_SOUND_FORMAT_PCMFLOAT:
        {
            float *inptr = (float *)src;

            if (channels == 1)
            {
                float f;
                float a, b, r1,r2,r3,r4;
                int len;

                len = outlength >> 2;
                while (len)
                {
                    f = (float)position->mLo * OO4GIG;
                    a = inptr[position->mHi + 0];
                    b = inptr[position->mHi + 1];
                    r1 = (a * (1.0f - f)) + (b * f);
                    position->mValue += speed->mValue;

                    f = (float)position->mLo * OO4GIG;
                    a = inptr[position->mHi + 0];
                    b = inptr[position->mHi + 1];
                    r2 = (a * (1.0f - f)) + (b * f);
                    position->mValue += speed->mValue;

                    f = (float)position->mLo * OO4GIG;
                    a = inptr[position->mHi + 0];
                    b = inptr[position->mHi + 1];
                    r3 = (a * (1.0f - f)) + (b * f);
                    position->mValue += speed->mValue;

                    f = (float)position->mLo * OO4GIG;
                    a = inptr[position->mHi + 0];
                    b = inptr[position->mHi + 1];
                    r4 = (a * (1.0f - f)) + (b * f);
                    position->mValue += speed->mValue;

                    out[0] = r1;
                    out[1] = r2;
                    out[2] = r3;
                    out[3] = r4;
                    len--;
                    out+=4;
                } 

                len = outlength & 3;
                while (len)
                {
                    f = position->mLo * OO4GIG;
                    a = inptr[position->mHi + 0];
                    b = inptr[position->mHi + 1];
                    r1 = (a * (1.0f - f)) + (b * f);

                    *out++ = r1;

                    position->mValue += speed->mValue;
                    len--;
                } 
            }
            else
            {
                while (outlength)
                {
                    int count;
                    float f = position->mLo * OO4GIG;

                    for (count = 0; count < channels; count++)
                    {
                        float p0 = inptr[((position->mHi + 0) * channels) + count];
                        float p1 = inptr[((position->mHi + 1) * channels) + count];
                        float r;

                        r = (p0 * (1.0f - f)) + (p1 * f);
                        *out++ = r;
                    }
                    position->mValue += speed->mValue;
                    outlength--;
                } 
            }
            break;
        }
        default:
        {
            break;
        }
    };
#if defined(PLATFORM_WINDOWS64)
    origPosPtr->mValue = pos.mValue;
#endif
}


