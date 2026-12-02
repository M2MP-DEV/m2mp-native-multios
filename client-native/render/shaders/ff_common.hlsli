// SPDX-License-Identifier: MIT
// ff_common.hlsli - constant layout that mirrors the DX9 fixed-function state.
// Filled by the StateManager (see README.md).
// Rules: float4/int4 alignment only (std140-compatible for SPIR-V/MSL), no bools (SM 4_0_level_9_x).
#ifndef FF_COMMON_HLSLI
#define FF_COMMON_HLSLI

// --- Bindings per target ---
// D3D11 (default): b0/b1, t0..t2, s0..s2.
// FF_SDL (SDL3 GPU, with FF_STAGE_VS or FF_STAGE_PS): convention of SDL_CreateGPUShader:
//   Vertex: uniform b[n] space1; pixel: uniform b[n] space3, texture/sampler t[n]/s[n] space2.
//   Vertex inputs use the semantic TEXCOORD<location> (SDL D3D12 rule), fixed
//   location per attribute: 0 position, 1 normal, 2 color0, 3 color1, 4 UV0, 5 UV1.
//   D3DCOLOR arrives as RGBA bytes (no BGRA vertex format) and is swizzled.
// FF_SPIRV (in addition to FF_SDL, glslang): combined samplers (sampler2D), because SDL
//   binds texture and sampler as a pair under Vulkan/Metal; location via vk::location.
#if defined(FF_SDL)
  #if defined(FF_STAGE_VS)
    #define FF_REG_CB(n) register(b##n, space1)
  #else
    #define FF_REG_CB(n) register(b##n, space3)
  #endif
  #define FF_REG_TEX(n) register(t##n, space2)
  #define FF_REG_SMP(n) register(s##n, space2)
  #define FF_COLOR_IN(c) (c).zyxw
#else
  #define FF_REG_CB(n) register(b##n)
  #define FF_REG_TEX(n) register(t##n)
  #define FF_REG_SMP(n) register(s##n)
  #define FF_COLOR_IN(c) (c)
#endif

#if defined(FF_SPIRV)
  #define FF_IN(loc, d3dsem) [[vk::location(loc)]]
  #define FF_SEM(loc, d3dsem) : TEXCOORD##loc
#elif defined(FF_SDL)
  #define FF_IN(loc, d3dsem)
  #define FF_SEM(loc, d3dsem) : TEXCOORD##loc
#else
  #define FF_IN(loc, d3dsem)
  #define FF_SEM(loc, d3dsem) : d3dsem
#endif

#define FF_MAX_LIGHTS 4
#define FF_MAX_STAGES 3

// --- Texture stage operations (D3DTOP_*) ---
#define FF_OP_DISABLE                   0
#define FF_OP_SELECTARG1                1
#define FF_OP_SELECTARG2                2
#define FF_OP_MODULATE                  3
#define FF_OP_ADD                       4
#define FF_OP_MODULATEALPHA_ADDCOLOR    5  // Arg1.rgb + Arg1.a * Arg2.rgb
#define FF_OP_MODULATEINVALPHA_ADDCOLOR 6  // (1 - Arg1.a) * Arg2.rgb + Arg1.rgb
#define FF_OP_BLENDDIFFUSEALPHA         7  // Arg1 * Diffuse.a + Arg2 * (1 - Diffuse.a)

// --- Arguments (D3DTA_*) ---
#define FF_ARG_CURRENT  0
#define FF_ARG_DIFFUSE  1
#define FF_ARG_TEXTURE  2
#define FF_ARG_TFACTOR  3

// --- Texcoord source (D3DTSS_TEXCOORDINDEX) ---
#define FF_TCI_SET0        0
#define FF_TCI_SET1        1
#define FF_TCI_CAMERAPOS   2  // D3DTSS_TCI_CAMERASPACEPOSITION
#define FF_TCI_REFLECTION  3  // D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR

// --- Light types (D3DLIGHT_*) ---
#define FF_LIGHT_POINT       1
#define FF_LIGHT_SPOT        2
#define FF_LIGHT_DIRECTIONAL 3

// --- Fog (D3DFOG_*) ---
#define FF_FOG_NONE   0
#define FF_FOG_EXP    1
#define FF_FOG_EXP2   2
#define FF_FOG_LINEAR 3

// --- Alpha test (D3DCMP_*) ---
#define FF_CMP_NEVER        1
#define FF_CMP_LESS         2
#define FF_CMP_EQUAL        3
#define FF_CMP_LESSEQUAL    4
#define FF_CMP_GREATER      5
#define FF_CMP_NOTEQUAL     6
#define FF_CMP_GREATEREQUAL 7
#define FF_CMP_ALWAYS       8

// --- Material source (D3DMCS_*) ---
#define FF_MCS_MATERIAL 0
#define FF_MCS_COLOR1   1  // Vertex diffuse
#define FF_MCS_COLOR2   2  // Vertex specular

struct FFLight
{
    float4 diffuse;
    float4 specular;
    float4 ambient;
    float4 positionVS;   // xyz: position in camera space, w: range
    float4 directionVS;  // xyz: direction in camera space (towards the object, as in D3D9), w: falloff
    float4 attenuation;  // x: att0, y: att1, z: att2, w: unused
    float4 spot;         // x: cos(theta/2), y: cos(phi/2), z: unused, w: unused
    int4   type;         // x: FF_LIGHT_*, yzw: unused
};

// b0: per object (changed often)
cbuffer FFTransforms : FF_REG_CB(0)
{
    float4x4 g_world;          // D3DTS_WORLD
    float4x4 g_worldView;      // World * View (precomputed)
    float4x4 g_worldViewProj;  // World * View * Proj (for XYZRHW: ortho matrix)
    // D3DTS_TEXTUREn with COUNT2: per stage the first 2 columns of the 4x4 matrix,
    // [2*s+0] = (m00 m10 m20 m30) -> u, [2*s+1] = (m01 m11 m21 m31) -> v.
    // Input as in D3D9: 2D set as (u, v, 1, 0), 3D source (camera position/reflection) as (x, y, z, 1).
    float4   g_texMat[FF_MAX_STAGES * 2];
    // xy: half-pixel offset in clip space (1/width, -1/height): D3D9 puts
    // pixel centers on integer coordinates, D3D10+/Vulkan/Metal on +0.5.
    float4   g_halfPixel;
};

// b1: material, light, fog, combiner (state, changed less often)
cbuffer FFState : FF_REG_CB(1)
{
    float4  g_matDiffuse;
    float4  g_matAmbient;
    float4  g_matSpecular;     // w: Power
    float4  g_matEmissive;
    float4  g_globalAmbient;   // D3DRS_AMBIENT
    float4  g_tfactor;         // D3DRS_TEXTUREFACTOR
    float4  g_fogColor;        // D3DRS_FOGCOLOR
    float4  g_fogParams;       // x: start, y: end, z: density, w: 1/(end-start)
    float4  g_alphaRef;        // x: ALPHAREF/255
    int4    g_fogMode;         // x: FF_FOG_*, y: RANGEFOGENABLE, z: FOGENABLE, w: unused
    int4    g_lightCtl;        // x: LIGHTING, y: number of active lights, z: SPECULARENABLE, w: LOCALVIEWER
    int4    g_matSource;       // x: diffuse, y: ambient, z: specular, w: emissive source (FF_MCS_*)
    int4    g_alphaTest;       // x: ALPHATESTENABLE, y: ALPHAFUNC, z: NORMALIZENORMALS, w: COLORVERTEX
    int4    g_stageColor[FF_MAX_STAGES]; // x: op, y: arg1, z: arg2, w: unused
    int4    g_stageAlpha[FF_MAX_STAGES]; // x: op, y: arg1, z: arg2, w: unused
    int4    g_stageTex[FF_MAX_STAGES];   // x: texcoord source, y: texture matrix on (COUNT2), zw: unused
    FFLight g_lights[FF_MAX_LIGHTS];
};

#if defined(FF_SHADOW)
// b2: sun shadows (receiver variants FF_SHADOW only).
// Two cascades in one atlas (width 2 x edge, height 1 x edge), cascade c in half c.
cbuffer FFShadow : FF_REG_CB(2)
{
    float4x4 g_shadowMat0;     // world -> light clip space, cascade 0 (near)
    float4x4 g_shadowMat1;     // cascade 1 (far)
    float4   g_shadowParams;   // x: strength 0..1, y: 1/edge (texel), z: filter (0, 1, 2), w: sun share without LIGHTING
    float4   g_shadowBias;     // x, y: depth offset per cascade, z, w: normal offset per cascade (world units)
    float4   g_shadowLight;    // xyz: direction to the sun (world, normalized), w: blend distance at the cascade edge (UV)
    float4   g_shadowFade;     // x: distance from the eye at which shadows fade out, y: 1 / fade length
    float4   g_shadowOrigin;   // xyz: reference point of the matrices (world); receivers compute relative to it so that large world coordinates do not cancel out in float
};
#endif

#endif
