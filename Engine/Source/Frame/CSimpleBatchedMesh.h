#ifndef ENGINE_SOURCE_FRAME_CSIMPLEBATCHEDMESH_H
#define ENGINE_SOURCE_FRAME_CSIMPLEBATCHEDMESH_H

#include <cstddef>
#include <cstdint>
#include "Engine/Source/Gx/Types.h"
#include "Engine/Source/Tempest/C2Vector.h"

class C3Vector;
class CGxShader;
class CGxTex;
class CImVector;
class CTexture;

class CSimpleBatchedMesh {
    public:
#if defined(WOWDECOMP_ARCH_64)
    CTexture* m_texture;
    CGxTex* m_textureID;
    CGxShader* m_shader;
    const C3Vector* m_position;
    const C2Vector* m_texCoord;
    const CImVector* m_color;
    const uint16_t* m_indices;
    EGxBlend m_alphaMode;
    uint32_t m_posCount;
    uint32_t m_colorCount;
    uint32_t m_idxCount;
    int32_t m_onAtlas;
    float m_atlasScale;
    C2Vector m_atlasOffset;
#else
    /* 0000 */ CTexture* m_texture;
    /* 0004 */ CGxTex* m_textureID;
    /* 0008 */ EGxBlend m_alphaMode;
    /* 000C */ CGxShader* m_shader;
    /* 0010 */ uint32_t m_posCount;
    /* 0014 */ const C3Vector* m_position;
    /* 0018 */ const C2Vector* m_texCoord;
    /* 001C */ const CImVector* m_color;
    /* 0020 */ uint32_t m_colorCount;
    /* 0024 */ const uint16_t* m_indices;
    /* 0028 */ uint32_t m_idxCount;
    /* 002C */ int32_t m_onAtlas;
    /* 0030 */ float m_atlasScale;
    /* 0034 */ C2Vector m_atlasOffset;
#endif
};

#endif
