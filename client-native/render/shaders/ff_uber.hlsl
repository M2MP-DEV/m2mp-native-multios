// SPDX-License-Identifier: MIT
// ff_uber.hlsl - uber-shader replacing the DX9 fixed-function pipeline (vertex + pixel).
// Targets: D3D11 vs_4_0/ps_4_0 (FL 10_0), later DXC/Slang -> SPIR-V/MSL.
// For FL 9_3 (vs_4_0_level_9_3/ps_4_0_level_9_3) see README.md: no dynamic
// loops/int branches over constants there -> variant FF_LEVEL_9_3 (unrolled, few branches).
//
// Vertex layout via define (exactly the FVF flags the client uses):
//   FF_VTX_NORMAL   D3DFVF_NORMAL
//   FF_VTX_DIFFUSE  D3DFVF_DIFFUSE
//   FF_VTX_SPECULAR D3DFVF_SPECULAR
//   FF_VTX_TEX0     D3DFVF_TEX1 (one set)
//   FF_VTX_TEX1     D3DFVF_TEX2 (second set)
//   FF_VTX_RHW      D3DFVF_XYZRHW: position is already in screen-space ortho, g_worldViewProj = ortho
// Further switches:
//   FF_NUM_STAGES   1..3 (default 2) - number of evaluated texture stages
//   FF_NO_LIGHTING  omit light code (UI, particles)
//   FF_NO_FOG       omit fog code
//   FF_LEVEL_9_3    variant for vs/ps_4_0_level_9_3: max. 2 lights unrolled, cheaper fog/specular
#include "ff_common.hlsli"

#ifdef FF_LEVEL_9_3
#define FF_LEVEL_9_3_LIGHTS 2
#endif

#ifndef FF_NUM_STAGES
#define FF_NUM_STAGES 2
#endif

#if defined(FF_SPIRV)
sampler2D g_ts0 : FF_REG_SMP(0);
sampler2D g_ts1 : FF_REG_SMP(1);
sampler2D g_ts2 : FF_REG_SMP(2);
#define FF_SAMPLE(i, uv) tex2D(g_ts##i, uv)
#else
Texture2D    g_tex0 : FF_REG_TEX(0);
Texture2D    g_tex1 : FF_REG_TEX(1);
Texture2D    g_tex2 : FF_REG_TEX(2);
SamplerState g_samp0 : FF_REG_SMP(0);
SamplerState g_samp1 : FF_REG_SMP(1);
SamplerState g_samp2 : FF_REG_SMP(2);
#define FF_SAMPLE(i, uv) g_tex##i.Sample(g_samp##i, uv)
#endif

// m2mp: sun shadows. FF_SHADOW: receivers (vertex and pixel variants, shadow atlas in
// slot 3, constants b2); FF_SHADOW_CASTER: pixel shader of the shadow casters (writes the depth).
#if defined(FF_SHADOW) && defined(FF_LEVEL_9_3)
#error FF_SHADOW is not available for feature level 9_3
#endif
#if defined(FF_SHADOW)
  #if defined(FF_SPIRV)
sampler2D g_ts3 : FF_REG_SMP(3);
    #define FF_SHADOW_TAP(uv) tex2Dlod(g_ts3, float4(uv, 0.0, 0.0)).r
  #else
Texture2D    g_tex3 : FF_REG_TEX(3);
SamplerState g_samp3 : FF_REG_SMP(3);
    #define FF_SHADOW_TAP(uv) g_tex3.SampleLevel(g_samp3, uv, 0.0).r
  #endif
#endif

struct VSIn
{
#ifdef FF_VTX_RHW
    FF_IN(0, POSITION) float4 pos      FF_SEM(0, POSITION);   // x, y, z, rhw
#else
    FF_IN(0, POSITION) float3 pos      FF_SEM(0, POSITION);
#endif
#ifdef FF_VTX_NORMAL
    FF_IN(1, NORMAL)   float3 normal   FF_SEM(1, NORMAL);
#endif
#ifdef FF_VTX_DIFFUSE
    FF_IN(2, COLOR0)   float4 diffuse  FF_SEM(2, COLOR0);     // D3D11: B8G8R8A8_UNORM wie D3DCOLOR
#endif
#ifdef FF_VTX_SPECULAR
    FF_IN(3, COLOR1)   float4 specular FF_SEM(3, COLOR1);
#endif
#ifdef FF_VTX_TEX0
    FF_IN(4, TEXCOORD0) float2 uv0     FF_SEM(4, TEXCOORD0);
#endif
#ifdef FF_VTX_TEX1
    FF_IN(5, TEXCOORD1) float2 uv1     FF_SEM(5, TEXCOORD1);
#endif
};

struct VSOut
{
    float4 pos      : SV_Position;
    float4 diffuse  : COLOR0;
    float4 specular : COLOR1;     // rgb: specular (additive), a: fog factor (1 = no fog)
    float2 uv0      : TEXCOORD0;
    float2 uv1      : TEXCOORD1;
    float2 uv2      : TEXCOORD2;
#ifdef FF_SHADOW
    float4 sc0      : TEXCOORD3;  // xyz: cascade 0 in light clip space, w: sun share of the lighting
    float4 sc1      : TEXCOORD4;  // xyz: cascade 1, w: distance from the eye (fade out at the end of the shadows)
#endif
};

// ---------------------------------------------------------------- Vertex

float2 ApplyTexMat(int stage, float4 v)
{
    return float2(dot(v, g_texMat[stage * 2 + 0]), dot(v, g_texMat[stage * 2 + 1]));
}

float2 StageTexcoord(int stage, float2 uvA, float2 uvB, float3 posVS, float3 reflVS)
{
    int src = g_stageTex[stage].x;
    float4 v;
    if (src == FF_TCI_SET1)            v = float4(uvB, 1.0, 0.0);
    else if (src == FF_TCI_CAMERAPOS)  v = float4(posVS, 1.0);
    else if (src == FF_TCI_REFLECTION) v = float4(reflVS, 1.0);
    else                               v = float4(uvA, 1.0, 0.0);
    // Without a texture matrix D3D9 takes the first two components.
    return g_stageTex[stage].y != 0 ? ApplyTexMat(stage, v) : v.xy;
}

float4 MatSource(int src, float4 matValue, float4 vDiffuse, float4 vSpecular)
{
    // COLORVERTEX off -> always material.
    if (g_alphaTest.w == 0) return matValue;
    if (src == FF_MCS_COLOR1) return vDiffuse;
    if (src == FF_MCS_COLOR2) return vSpecular;
    return matValue;
}

#ifdef FF_LEVEL_9_3
// FL 9_3 (vs_2_x, 256 instruction slots): fixed FF_LEVEL_9_3_LIGHTS lights, unrolled, without
// light-type branching. Simplifications compared to 10_0+ (see README.md):
//  - Directional and point/spot via lerp instead of if; inactive lights via factor 0.
//  - Spot cone linear between phi and theta (falloff 1.0, D3D9 default), no pow.
//  - Specular always with viewer (0,0,-1) (LOCALVIEWER off), without ndl>0 branch.
void Lighting(float3 posVS, float3 nVS, float4 vDiffuse, float4 vSpecular,
              out float4 outDiffuse, out float3 outSpecular)
{
    // Evaluate material sources as a vector (one comparison for all four instead of four MatSource chains).
    float  cv  = g_alphaTest.w != 0 ? 1.0 : 0.0;   // COLORVERTEX
    float4 c1  = (g_matSource == FF_MCS_COLOR1) ? cv : 0.0;
    float4 c2  = (g_matSource == FF_MCS_COLOR2) ? cv : 0.0;
    float4 mDiff = g_matDiffuse + c1.x * (vDiffuse - g_matDiffuse) + c2.x * (vSpecular - g_matDiffuse);
    float3 mAmb  = g_matAmbient.rgb  + c1.y * (vDiffuse.rgb - g_matAmbient.rgb)  + c2.y * (vSpecular.rgb - g_matAmbient.rgb);
    float3 mSpec = g_matSpecular.rgb + c1.z * (vDiffuse.rgb - g_matSpecular.rgb) + c2.z * (vSpecular.rgb - g_matSpecular.rgb);
    float3 mEmis = g_matEmissive.rgb + c1.w * (vDiffuse.rgb - g_matEmissive.rgb) + c2.w * (vSpecular.rgb - g_matEmissive.rgb);

    float3 ambient = g_globalAmbient.rgb;
    float3 diffuse = 0;
    float3 spec    = 0;
    float  power   = max(g_matSpecular.w, 1e-6);

    [unroll] for (int i = 0; i < FF_LEVEL_9_3_LIGHTS; ++i)
    {
        FFLight L = g_lights[i];
        float isDir  = L.type.x == FF_LIGHT_DIRECTIONAL ? 1.0 : 0.0;
        float isSpot = L.type.x == FF_LIGHT_SPOT ? 1.0 : 0.0;
        float3 d = L.positionVS.xyz - posVS;
        float  dist = length(d);
        float3 toLight = lerp(d / max(dist, 1e-6), -L.directionVS.xyz, isDir);
        float  att = dist <= L.positionVS.w
            ? 1.0 / max(dot(L.attenuation.xyz, float3(1.0, dist, dist * dist)), 1e-6)
            : 0.0;
        float rho  = dot(-toLight, L.directionVS.xyz);
        float cone = saturate((rho - L.spot.y) / max(L.spot.x - L.spot.y, 1e-6));
        att *= lerp(1.0, cone, isSpot);
        att  = lerp(att, 1.0, isDir) * (i < g_lightCtl.y ? 1.0 : 0.0);

        float ndl = saturate(dot(nVS, toLight));
        ambient += L.ambient.rgb * att;
        diffuse += L.diffuse.rgb * (ndl * att);
        float3 h = normalize(toLight + float3(0, 0, -1));
        spec += L.specular.rgb * (pow(saturate(dot(nVS, h)), power) * (ndl > 0 ? att : 0.0));
    }

    outDiffuse  = float4(mEmis + ambient * mAmb + diffuse * mDiff.rgb, mDiff.a);
    outSpecular = g_lightCtl.z != 0 ? spec * mSpec : float3(0, 0, 0);
}
#else
void Lighting(float3 posVS, float3 nVS, float4 vDiffuse, float4 vSpecular,
              out float4 outDiffuse, out float3 outSpecular)
{
    float4 mDiff = MatSource(g_matSource.x, g_matDiffuse,  vDiffuse, vSpecular);
    float4 mAmb  = MatSource(g_matSource.y, g_matAmbient,  vDiffuse, vSpecular);
    float4 mSpec = MatSource(g_matSource.z, g_matSpecular, vDiffuse, vSpecular);
    float4 mEmis = MatSource(g_matSource.w, g_matEmissive, vDiffuse, vSpecular);

    float3 ambient = g_globalAmbient.rgb;
    float3 diffuse = 0;
    float3 spec    = 0;
    float3 toEye   = g_lightCtl.w != 0 ? normalize(-posVS) : float3(0, 0, -1);

    [loop] for (int i = 0; i < FF_MAX_LIGHTS; ++i)
    {
        if (i >= g_lightCtl.y) break;
        FFLight L = g_lights[i];
        float3 toLight;
        float  att = 1.0;
        if (L.type.x == FF_LIGHT_DIRECTIONAL)
        {
            toLight = -L.directionVS.xyz;
        }
        else
        {
            float3 d = L.positionVS.xyz - posVS;
            float  dist = length(d);
            toLight = d / max(dist, 1e-6);
            att = dist <= L.positionVS.w
                ? 1.0 / max(L.attenuation.x + L.attenuation.y * dist + L.attenuation.z * dist * dist, 1e-6)
                : 0.0;
            if (L.type.x == FF_LIGHT_SPOT)
            {
                float rho = dot(-toLight, L.directionVS.xyz);
                float sp = saturate((rho - L.spot.y) / max(L.spot.x - L.spot.y, 1e-6));
                att *= rho > L.spot.x ? 1.0 : pow(sp, max(L.directionVS.w, 1e-6));
            }
        }
        float ndl = saturate(dot(nVS, toLight));
        ambient += L.ambient.rgb * att;
        diffuse += L.diffuse.rgb * ndl * att;
        if (g_lightCtl.z != 0 && ndl > 0)
        {
            float3 h = normalize(toEye + toLight);
            spec += L.specular.rgb * pow(saturate(dot(nVS, h)), max(g_matSpecular.w, 1e-6)) * att;
        }
    }

    outDiffuse  = float4(mEmis.rgb + ambient * mAmb.rgb + diffuse * mDiff.rgb, mDiff.a);
    outSpecular = g_lightCtl.z != 0 ? spec * mSpec.rgb : float3(0, 0, 0);
}
#endif

#ifdef FF_LEVEL_9_3
// FL 9_3: branch-free, LINEAR and EXP only (the client does not use EXP2; EXP2 is treated like EXP).
float FogFactor(float3 posVS)
{
    float d   = g_fogMode.y != 0 ? length(posVS) : abs(posVS.z);
    float lin = saturate((g_fogParams.y - d) * g_fogParams.w);
    float ex  = saturate(exp(-d * g_fogParams.z));
    float f   = g_fogMode.x == FF_FOG_LINEAR ? lin : ex;
    return (g_fogMode.z == 0 || g_fogMode.x == FF_FOG_NONE) ? 1.0 : f;
}
#else
float FogFactor(float3 posVS)
{
    // Vertex fog (FOGVERTEXMODE); the client uses FOGTABLEMODE only with the same parameters
    // and it is likewise evaluated per vertex here (small deviation, see README).
    if (g_fogMode.z == 0 || g_fogMode.x == FF_FOG_NONE) return 1.0;
    float d = g_fogMode.y != 0 ? length(posVS) : abs(posVS.z);
    if (g_fogMode.x == FF_FOG_LINEAR) return saturate((g_fogParams.y - d) * g_fogParams.w);
    float e = d * g_fogParams.z;
    if (g_fogMode.x == FF_FOG_EXP2) return saturate(exp(-e * e));
    return saturate(exp(-e));
}
#endif

#ifdef FF_SHADOW
// Share of directional light 0 (sun/moon) in the vertex lighting: only it is shadowed,
// ambient light stays. lit = lighting before the saturate.
float SunShare(float3 nVS, float4 lit, float4 vDiffuse, float4 vSpecular)
{
    if (g_lightCtl.x == 0) return g_shadowParams.w;
    if (g_lightCtl.y < 1 || g_lights[0].type.x != FF_LIGHT_DIRECTIONAL) return 0.0;
    float4 mDiff = MatSource(g_matSource.x, g_matDiffuse, vDiffuse, vSpecular);
    float ndl = saturate(dot(nVS, -g_lights[0].directionVS.xyz));
    const float3 lum = float3(0.299, 0.587, 0.114);
    float sun = dot(g_lights[0].diffuse.rgb * mDiff.rgb, lum) * ndl;
    return saturate(sun / max(dot(saturate(lit.rgb), lum), 1e-3));
}
#endif

VSOut VSMain(VSIn i)
{
    VSOut o;
    float4 vDiffuse  = float4(1, 1, 1, 1);
    float4 vSpecular = float4(0, 0, 0, 0);
#ifdef FF_VTX_DIFFUSE
    vDiffuse = FF_COLOR_IN(i.diffuse);
#endif
#ifdef FF_VTX_SPECULAR
    vSpecular = FF_COLOR_IN(i.specular);
#endif
    float2 uvA = 0, uvB = 0;
#ifdef FF_VTX_TEX0
    uvA = i.uv0;
#endif
#ifdef FF_VTX_TEX1
    uvB = i.uv1;
#endif

#ifdef FF_VTX_RHW
    // Pre-transformed: g_worldViewProj is the ortho matrix pixel -> clip.
    o.pos = mul(float4(i.pos.xyz, 1.0), g_worldViewProj);
    float3 posVS = float3(i.pos.xy, i.pos.z);
    float3 nVS = float3(0, 0, -1);
#else
    float4 p = float4(i.pos, 1.0);
    o.pos = mul(p, g_worldViewProj);
    float3 posVS = mul(p, g_worldView).xyz;
  #ifdef FF_VTX_NORMAL
    float3 nVS = mul(i.normal, (float3x3)g_worldView);
    if (g_alphaTest.z != 0) nVS = normalize(nVS);
  #else
    float3 nVS = float3(0, 0, -1);
  #endif
#endif
    float3 reflVS = reflect(normalize(posVS), normalize(nVS));

    o.diffuse  = vDiffuse;
    o.specular = float4(vSpecular.rgb, 1.0);
#ifdef FF_SHADOW
    float sunShare = g_shadowParams.w;
#endif
#if !defined(FF_NO_LIGHTING) && !defined(FF_VTX_RHW)
    if (g_lightCtl.x != 0)
    {
        float4 d; float3 s;
        Lighting(posVS, nVS, vDiffuse, vSpecular, d, s);
        o.diffuse  = saturate(d);
        o.specular = float4(saturate(s), 1.0);
  #ifdef FF_SHADOW
        sunShare = SunShare(nVS, d, vDiffuse, vSpecular);
  #endif
    }
#endif
#if defined(FF_SHADOW) && !defined(FF_VTX_RHW)
    {
        // Normal offset against self-shadow acne; without a normal, towards the sun.
        // Computed relative to the reference point: the matrices carry no large
        // translation, so the rounding does not depend on the camera.
        float3 wp = mul(p, g_world).xyz - g_shadowOrigin.xyz;
  #ifdef FF_VTX_NORMAL
        float3 nW = normalize(mul(i.normal, (float3x3)g_world));
        if (g_lightCtl.x == 0) sunShare *= saturate(dot(nW, g_shadowLight.xyz) * 4.0);
  #else
        float3 nW = g_shadowLight.xyz;
  #endif
        o.sc0 = float4(mul(float4(wp + nW * g_shadowBias.z, 1.0), g_shadowMat0).xyz, sunShare);
        o.sc1 = float4(mul(float4(wp + nW * g_shadowBias.w, 1.0), g_shadowMat1).xyz, length(posVS));
    }
#elif defined(FF_SHADOW)
    o.sc0 = float4(0, 0, 0, 0);
    o.sc1 = float4(0, 0, 0, 0);
#endif
#if !defined(FF_NO_FOG) && !defined(FF_VTX_RHW)
    o.specular.a = FogFactor(posVS);
#endif

    // D3D9 pixel center (see g_halfPixel)
    o.pos.xy += g_halfPixel.xy * o.pos.w;

    o.uv0 = StageTexcoord(0, uvA, uvB, posVS, reflVS);
#if defined(FF_LEVEL_9_3) && FF_NUM_STAGES < 2
    o.uv1 = 0;
#else
    o.uv1 = StageTexcoord(1, uvA, uvB, posVS, reflVS);
#endif
#if defined(FF_LEVEL_9_3) && FF_NUM_STAGES < 3
    o.uv2 = 0;   // FL 9_3: compute only the evaluated stages
#else
    o.uv2 = StageTexcoord(2, uvA, uvB, posVS, reflVS);
#endif
    return o;
}

// ---------------------------------------------------------------- Pixel

float4 SelectArg(int arg, float4 current, float4 diffuse, float4 tex)
{
    if (arg == FF_ARG_DIFFUSE) return diffuse;
    if (arg == FF_ARG_TEXTURE) return tex;
    if (arg == FF_ARG_TFACTOR) return g_tfactor;
    return current;
}

float4 Combine(int op, float4 a1, float4 a2, float diffuseAlpha)
{
    if (op == FF_OP_SELECTARG1) return a1;
    if (op == FF_OP_SELECTARG2) return a2;
    if (op == FF_OP_MODULATE)   return a1 * a2;
    if (op == FF_OP_ADD)        return saturate(a1 + a2);
    if (op == FF_OP_MODULATEALPHA_ADDCOLOR)    return saturate(float4(a1.rgb + a1.a * a2.rgb, a1.a));
    if (op == FF_OP_MODULATEINVALPHA_ADDCOLOR) return saturate(float4(a1.rgb + (1.0 - a1.a) * a2.rgb, a1.a));
    if (op == FF_OP_BLENDDIFFUSEALPHA)         return lerp(a2, a1, diffuseAlpha);
    return a1;
}

// Returns false if the stage is DISABLE (ends the chain as in D3D9).
bool RunStage(int s, float4 tex, float4 diffuse, inout float4 current)
{
    int4 c = g_stageColor[s];
    if (c.x == FF_OP_DISABLE) return false;
    int4 a = g_stageAlpha[s];
    float4 rc = Combine(c.x, SelectArg(c.y, current, diffuse, tex), SelectArg(c.z, current, diffuse, tex), diffuse.a);
    float4 ra = a.x == FF_OP_DISABLE ? current
              : Combine(a.x, SelectArg(a.y, current, diffuse, tex), SelectArg(a.z, current, diffuse, tex), diffuse.a);
    current = float4(rc.rgb, ra.a);
    return true;
}

bool AlphaPass(float a, float r)
{
    int f = g_alphaTest.y;
    if (f == FF_CMP_NEVER)        return false;
    if (f == FF_CMP_LESS)         return a <  r;
    if (f == FF_CMP_EQUAL)        return a == r;
    if (f == FF_CMP_LESSEQUAL)    return a <= r;
    if (f == FF_CMP_GREATER)      return a >  r;
    if (f == FF_CMP_NOTEQUAL)     return a != r;
    if (f == FF_CMP_GREATEREQUAL) return a >= r;
    return true;
}

#ifdef FF_SHADOW
// Bilinear comparison at texel position t (atlas texel), depth z: four point taps,
// result weighted like a linear filter (soft edge without a comparison sampler).
float ShadowBilinear(float2 t, float z, float2 texel)
{
    float2 b = floor(t - 0.5);
    float2 f = t - 0.5 - b;
    float2 uv = (b + 0.5) * texel;
    float s00 = z <= FF_SHADOW_TAP(uv) ? 1.0 : 0.0;
    float s10 = z <= FF_SHADOW_TAP(uv + float2(texel.x, 0.0)) ? 1.0 : 0.0;
    float s01 = z <= FF_SHADOW_TAP(uv + float2(0.0, texel.y)) ? 1.0 : 0.0;
    float s11 = z <= FF_SHADOW_TAP(uv + texel) ? 1.0 : 0.0;
    return lerp(lerp(s00, s10, f.x), lerp(s01, s11, f.x), f.y);
}

// Visibility of the sun in cascade c (0/1) for light clip coordinates sc; filter 0..2.
float ShadowCascade(float c, float3 sc, float bias, float filter)
{
    float size = 1.0 / g_shadowParams.y;
    float2 uv = float2(sc.x * 0.5 + 0.5, 0.5 - sc.y * 0.5);
    float2 t = float2((uv.x + c) * size, uv.y * size);          // Atlas: 2 x size wide
    float2 texel = float2(0.5 * g_shadowParams.y, g_shadowParams.y);
    float z = sc.z - bias;
    if (filter < 0.5) return ShadowBilinear(t, z, texel);
    if (filter < 1.5)
    {
        float s = ShadowBilinear(t + float2(-0.75, -0.75), z, texel) + ShadowBilinear(t + float2(0.75, -0.75), z, texel)
                + ShadowBilinear(t + float2(-0.75, 0.75), z, texel) + ShadowBilinear(t + float2(0.75, 0.75), z, texel);
        return s * 0.25;
    }
    float s = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y)
        [unroll] for (int x = -1; x <= 1; ++x)
            s += ShadowBilinear(t + float2(x, y) * 1.25, z, texel);
    return s * (1.0 / 9.0);
}

// Distance to the cascade edge in UV (negative = outside)
float CascadeEdge(float3 sc)
{
    float2 a = 1.0 - abs(sc.xy);
    return min(min(a.x, a.y) * 0.5, min(sc.z, 1.0 - sc.z));
}

float SunVisibility(float4 sc0, float4 sc1)
{
    float band = g_shadowLight.w;
    float margin = 3.0 * g_shadowParams.y;                       // PCF taps stay inside the cascade
    float filter = g_shadowParams.z;
    float e0 = CascadeEdge(sc0.xyz) - margin;
    float e1 = CascadeEdge(sc1.xyz) - margin;
    float v1 = 1.0;
    if (e1 > 0.0) v1 = lerp(1.0, ShadowCascade(1.0, sc1.xyz, g_shadowBias.y, min(filter, 1.0)), saturate(e1 / band));
    if (e0 <= 0.0) return v1;
    float v0 = ShadowCascade(0.0, sc0.xyz, g_shadowBias.x, filter);
    return lerp(v1, v0, saturate(e0 / band));
}
#endif

float4 PSMain(VSOut i) : SV_Target
{
    float4 diffuse = i.diffuse;
    float4 current = diffuse;   // CURRENT in stage 0 = diffuse (D3D9 rule)

    // All samples before the branch: gradients stay defined (SM4/SPIR-V rules).
    float4 t0 = FF_SAMPLE(0, i.uv0);
#if FF_NUM_STAGES > 1
    float4 t1 = FF_SAMPLE(1, i.uv1);
#endif
#if FF_NUM_STAGES > 2
    float4 t2 = FF_SAMPLE(2, i.uv2);
#endif

    if (RunStage(0, t0, diffuse, current))
    {
#if FF_NUM_STAGES > 1
        if (RunStage(1, t1, diffuse, current))
        {
  #if FF_NUM_STAGES > 2
            RunStage(2, t2, diffuse, current);
  #endif
        }
#endif
    }

    // Specular is added after the stages (D3DRS_SPECULARENABLE).
    if (g_lightCtl.z != 0) current.rgb = saturate(current.rgb + i.specular.rgb);

    if (g_alphaTest.x != 0 && !AlphaPass(current.a, g_alphaRef.x))
        discard;

#ifdef FF_SHADOW
    // only the sun share of the lighting is shadowed (before the fog)
    // fade out softly at the end of the shadow range instead of cutting off at the cascade boundary
    float k = i.sc0.w * g_shadowParams.x * saturate(1.0 - (i.sc1.w - g_shadowFade.x) * g_shadowFade.y);
    if (k > 0.002)
        current.rgb *= 1.0 - k * (1.0 - SunVisibility(i.sc0, i.sc1));
#endif

#ifndef FF_NO_FOG
    current.rgb = lerp(g_fogColor.rgb, current.rgb, i.specular.a);
#endif
    return current;
}

#ifdef FF_SHADOW_CASTER
// m2mp: shadow caster. Writes the light-space depth into an R32F target; alpha test as in
// stage 0 of the fixed function (fences, foliage with alpha channel), nothing else.
float4 PSShadowCaster(VSOut i) : SV_Target
{
    float4 current = i.diffuse;
    float4 t0 = FF_SAMPLE(0, i.uv0);
    RunStage(0, t0, i.diffuse, current);
    if (g_alphaTest.x != 0 && !AlphaPass(current.a, g_alphaRef.x))
        discard;
    return float4(i.pos.z, 0.0, 0.0, 1.0);
}
#endif

#ifdef FF_POST_CAS
// ---------------------------------------------------------------- Post-processing
// m2mp: sharpening in the style of AMD CAS (adaptive, limits overshoot) with
// bilinear upscaling, for the resolution scaling of the world (D3D9 bridge).
// Inputs without own constants: uv0 = image position in the source, uv1 = texel size
// of the source (1/width, 1/height), g_tfactor.a = strength 0..1 (0 = upscale only).
float4 PSCas(VSOut i) : SV_Target
{
    float2 uv = i.uv0, t = i.uv1;
    float3 a = FF_SAMPLE(0, uv + float2(-t.x, -t.y)).rgb;
    float3 b = FF_SAMPLE(0, uv + float2( 0.0, -t.y)).rgb;
    float3 c = FF_SAMPLE(0, uv + float2( t.x, -t.y)).rgb;
    float3 d = FF_SAMPLE(0, uv + float2(-t.x,  0.0)).rgb;
    float3 e = FF_SAMPLE(0, uv).rgb;
    float3 f = FF_SAMPLE(0, uv + float2( t.x,  0.0)).rgb;
    float3 g = FF_SAMPLE(0, uv + float2(-t.x,  t.y)).rgb;
    float3 h = FF_SAMPLE(0, uv + float2( 0.0,  t.y)).rgb;
    float3 k = FF_SAMPLE(0, uv + float2( t.x,  t.y)).rgb;

    // soft minimum/maximum: cross plus diagonals
    float3 mnC = min(min(min(d, e), min(f, b)), h);
    float3 mxC = max(max(max(d, e), max(f, b)), h);
    float3 mn = mnC + min(mnC, min(min(a, c), min(g, k)));
    float3 mx = mxC + max(mxC, max(max(a, c), max(g, k)));

    // gain: low contrast -> more sharpening, near black/white -> less
    float3 amp = saturate(min(mn, 2.0 - mx) / max(mx, 1e-4));
    amp = sqrt(amp);
    float peak = -1.0 / lerp(8.0, 5.0, saturate(g_tfactor.a));
    float3 w = amp * peak;
    float3 o = (b * w + d * w + f * w + h * w + e) / (1.0 + 4.0 * w);
    return float4(saturate(o), 1.0);
}
#endif

#ifdef FF_POST_EASU
// ---------------------------------------------------------------- Post-processing
// m2mp: upscaling in the style of AMD FSR 1 (EASU) for the resolution scaling of the
// world (D3D9 bridge): 12 taps, edge direction and strength from the four nearest
// source pixels, Lanczos-2 kernel stretched along the edge (approximated), result clamped to
// minimum/maximum of the four nearest pixels (no overshoot). Sharpening
// follows as a separate pass (PSCas at full resolution).
// Inputs as for PSCas: uv0 = image position, uv1 = texel size of the source.
float EasuLuma(float3 c) { return c.g + 0.5 * (c.r + c.b); }

// Contribution of one source pixel: off = distance to the target point in source pixels
void EasuTap(inout float3 acc, inout float accW, float2 off, float2 dir, float2 len, float lob, float clp, float3 c)
{
    float2 v = float2(off.x * dir.x + off.y * dir.y, off.x * -dir.y + off.y * dir.x) * len;
    float d2 = min(dot(v, v), clp);
    float wB = 0.4 * d2 - 1.0;
    float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = 1.5625 * wB - 0.5625;
    float w = wB * wA;
    acc += c * w;
    accW += w;
}

// Direction and edge strength around a source pixel (cross l, r, o, u around z), weighted with w
void EasuSet(inout float2 dir, inout float len, float w, float l, float z, float r, float u, float o)
{
    float dc = z - l, cb = r - z;
    float dirX = r - l;
    float lenX = saturate(abs(dirX) / max(max(abs(dc), abs(cb)), 1e-5));
    float ec = z - o, ce = u - z;
    float dirY = u - o;
    float lenY = saturate(abs(dirY) / max(max(abs(ec), abs(ce)), 1e-5));
    dir += float2(dirX, dirY) * w;
    len += (lenX * lenX + lenY * lenY) * w;
}

float4 PSEasu(VSOut i) : SV_Target
{
    float2 t = i.uv1;
    float2 pp = i.uv0 / t - 0.5;
    float2 fp = floor(pp);
    float2 f = pp - fp;
    float2 p0 = (fp + 0.5) * t;
    //     b c
    //   e f g h
    //   i j k l
    //     n o
    float3 cb = FF_SAMPLE(0, p0 + float2( 0.0, -1.0) * t).rgb;
    float3 cc = FF_SAMPLE(0, p0 + float2( 1.0, -1.0) * t).rgb;
    float3 ce = FF_SAMPLE(0, p0 + float2(-1.0,  0.0) * t).rgb;
    float3 cf = FF_SAMPLE(0, p0).rgb;
    float3 cg = FF_SAMPLE(0, p0 + float2( 1.0,  0.0) * t).rgb;
    float3 ch = FF_SAMPLE(0, p0 + float2( 2.0,  0.0) * t).rgb;
    float3 ci = FF_SAMPLE(0, p0 + float2(-1.0,  1.0) * t).rgb;
    float3 cj = FF_SAMPLE(0, p0 + float2( 0.0,  1.0) * t).rgb;
    float3 ck = FF_SAMPLE(0, p0 + float2( 1.0,  1.0) * t).rgb;
    float3 cl = FF_SAMPLE(0, p0 + float2( 2.0,  1.0) * t).rgb;
    float3 cn = FF_SAMPLE(0, p0 + float2( 0.0,  2.0) * t).rgb;
    float3 co = FF_SAMPLE(0, p0 + float2( 1.0,  2.0) * t).rgb;
    float lb = EasuLuma(cb), lc = EasuLuma(cc), le = EasuLuma(ce), lf = EasuLuma(cf);
    float lg = EasuLuma(cg), lh = EasuLuma(ch), li = EasuLuma(ci), lj = EasuLuma(cj);
    float lk = EasuLuma(ck), ll = EasuLuma(cl), ln = EasuLuma(cn), lo = EasuLuma(co);

    // Direction and length, bilinear from the four nearest pixels f g j k
    float2 dir = float2(0.0, 0.0);
    float len = 0.0;
    EasuSet(dir, len, (1.0 - f.x) * (1.0 - f.y), le, lf, lg, lj, lb);
    EasuSet(dir, len, f.x * (1.0 - f.y), lf, lg, lh, lk, lc);
    EasuSet(dir, len, (1.0 - f.x) * f.y, li, lj, lk, ln, lf);
    EasuSet(dir, len, f.x * f.y, lj, lk, ll, lo, lg);

    float dd = dot(dir, dir);
    dir = dd < (1.0 / 32768.0) ? float2(1.0, 0.0) : dir * rsqrt(dd);
    len = 0.5 * len;
    len *= len;
    float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));
    float2 len2 = float2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    float clp = 1.0 / lob;

    float3 acc = float3(0.0, 0.0, 0.0);
    float accW = 0.0;
    EasuTap(acc, accW, float2( 0.0, -1.0) - f, dir, len2, lob, clp, cb);
    EasuTap(acc, accW, float2( 1.0, -1.0) - f, dir, len2, lob, clp, cc);
    EasuTap(acc, accW, float2(-1.0,  1.0) - f, dir, len2, lob, clp, ci);
    EasuTap(acc, accW, float2( 0.0,  1.0) - f, dir, len2, lob, clp, cj);
    EasuTap(acc, accW, float2( 0.0,  0.0) - f, dir, len2, lob, clp, cf);
    EasuTap(acc, accW, float2(-1.0,  0.0) - f, dir, len2, lob, clp, ce);
    EasuTap(acc, accW, float2( 1.0,  1.0) - f, dir, len2, lob, clp, ck);
    EasuTap(acc, accW, float2( 2.0,  1.0) - f, dir, len2, lob, clp, cl);
    EasuTap(acc, accW, float2( 2.0,  0.0) - f, dir, len2, lob, clp, ch);
    EasuTap(acc, accW, float2( 1.0,  0.0) - f, dir, len2, lob, clp, cg);
    EasuTap(acc, accW, float2( 1.0,  2.0) - f, dir, len2, lob, clp, co);
    EasuTap(acc, accW, float2( 0.0,  2.0) - f, dir, len2, lob, clp, cn);

    float3 mn = min(min(cf, cg), min(cj, ck));
    float3 mx = max(max(cf, cg), max(cj, ck));
    float3 o = clamp(acc / max(accW, 1e-5), mn, mx);
    return float4(saturate(o), 1.0);
}
#endif
