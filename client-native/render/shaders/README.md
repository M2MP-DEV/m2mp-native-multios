<!-- SPDX-License-Identifier: MIT -->
# Fixed-function uber-shader

Replacement of the Direct3D 9 fixed-function pipeline for the RHI. One HLSL source is compiled into vertex and pixel
shader variants for every backend: DXIL for Direct3D 12 (dxc), SPIR-V for Vulkan (glslang), MSL for Metal and GLSL ES
3.00 for the GLES3 backend (WebGL2), the last two through SPIRV-Cross from the SPIR-V. `build_shaders.py` writes one
shader pack per format; the client loads it at run time from `<working directory>/shaders`.

| File | Content |
|---|---|
| `ff_common.hlsli` | constant layout (`FFTransforms` b0, `FFState` b1) and codes (`FF_OP_*`, `FF_ARG_*`, `FF_TCI_*`, `FF_FOG_*`, `FF_CMP_*`, `FF_MCS_*`) |
| `ff_uber.hlsl` | `VSMain`, `PSMain` and the post-processing pixel shaders |
| `build_shaders.py` | compiles all variants and writes the pack |

    python3 build_shaders.py --out <folder> [--formats dxil,spirv,msl,glsl] [--dxc ...] [--glslang ...] [--spirv-cross ...]

For GLSL the vertex shaders negate y and move depth from 0..1 to -1..1, so every render target keeps the Direct3D
row order (top row first); the varyings are renamed `v<location>` because GLSL ES 3.00 matches them by name.
A format whose compiler is missing is skipped with a message. glslang and SPIRV-Cross are build tools only; nothing of
them is linked into the client.

## Origin

Both files were written for this project (first version 2026-11-10) from the documented behaviour of the Direct3D 9
fixed-function pipeline, the transform, lighting, texture stage, fog and alpha test rules listed below. They contain
no code taken from a DirectX SDK sample. A comparison with the public fixed-function emulation sample
`FixedFuncEMU.fx` (github.com/walbourn/directx-sdk-samples, MIT) with comments removed finds no shared lines longer
than a constant initialiser and no match in `ff_common.hlsli`.

## Coverage of the Direct3D 9 fixed function

| Feature | State | How |
|---|---|---|
| FVF `XYZ`, `NORMAL`, `DIFFUSE`, `SPECULAR`, `TEX1`, `TEX2` | yes | defines `FF_VTX_NORMAL/DIFFUSE/SPECULAR/TEX0/TEX1` |
| FVF `XYZRHW` | yes | `FF_VTX_RHW`, `g_worldViewProj` is an orthographic pixel-to-clip matrix; no lighting, no fog |
| `PT`, `PDT`, `POINT` layouts | yes | combination of the defines |
| Granny rigid vertex (position, normal, texture) | yes | `FF_VTX_NORMAL` and `FF_VTX_TEX0` |
| SpeedTree vertex formats | no | own shaders through the raw shader path of the RHI |
| Ops `DISABLE`, `SELECTARG1/2`, `MODULATE`, `ADD`, `MODULATEALPHA_ADDCOLOR`, `MODULATEINVALPHA_ADDCOLOR`, `BLENDDIFFUSEALPHA` | yes | `Combine()`, colour and alpha separately; `DISABLE` ends the chain |
| Args `TEXTURE`, `DIFFUSE`, `CURRENT`, `TFACTOR` | yes | `SelectArg()` |
| Stages 0 to 2 | yes | `FF_NUM_STAGES` 1 to 3 (default 2) |
| Texture coordinate source set 0/1, `CAMERASPACEPOSITION`, `CAMERASPACEREFLECTIONVECTOR` | yes | `StageTexcoord()` in the vertex shader |
| Texture matrix `COUNT2`/`DISABLE` per stage | yes | `g_texMat` (two columns per stage), input (u,v,1,0) or (x,y,z,1) as in Direct3D 9 |
| `TEXTUREFACTOR` | yes | `g_tfactor` |
| `WRAP0..7` | not needed | default state only |
| Alpha test `ALPHATESTENABLE/FUNC/REF` | yes | `discard` in the pixel shader, all `D3DCMP_*` |
| Blend, depth, rasteriser | not here | pipeline object of the RHI |
| `LIGHTING`, `COLORVERTEX`, `*MATERIALSOURCE`, `AMBIENT`, `SPECULARENABLE`, `NORMALIZENORMALS`, `LOCALVIEWER` | yes | `Lighting()`, `g_lightCtl`, `g_matSource`, `g_alphaTest.zw` |
| Directional, point and spot lights, up to 4 active | yes | `g_lights[4]`, attenuation 0/1/2, range, spot cone with falloff |
| Fog `LINEAR`, `EXP`, `NONE`, `RANGEFOGENABLE` | yes | `FogFactor()` per vertex; `EXP2` as well |
| `FOGTABLEMODE` | approximated | per vertex instead of per pixel |
| Specular added after the stages | yes | `i.specular.rgb` after the chain |
| Samplers | not here | sampler cache of the RHI, `s0..s2` |
| Primitives, formats | not here | RHI |

## Variants

- **Preprocessor (variants in the pack):** only what changes the input layout or the output: vertex layout
  (`FF_VTX_*`), `FF_NUM_STAGES`, `FF_NO_LIGHTING`, `FF_NO_FOG`. Vertex shaders per layout id of `ff/FFTranslator.h`
  (48 variants), pixel shaders per stage count, post-processing pixel shaders from key 16 (16 sharpening, 17 upscaling),
  sun-shadow receivers (`FF_SHADOW`, vertex key `0x100 | layout`, pixel key 32 + stage count) and the caster (key 48).
- **Dynamic branching on constants:** stage ops and arguments, texture coordinate source, texture matrix on or off,
  number and type of lights, material source, fog mode, alpha test. The conditions are uniform per draw, so a state
  change is a constant update, not a shader change.
- **Specialisation later:** the same `int4` fields can become specialisation constants (Vulkan `constant_id`, Metal
  function constants). The layout is std140-compatible (only `float4`, `int4`, `float4x4`, no `bool`).
- **Gradients:** all textures are sampled before branching, so derivatives stay defined (required by SPIR-V).

### Feature level 9_3

`FF_LEVEL_9_3` (set for vertex and pixel shader) keeps the vertex shader within the 256 instruction slots of vs_2_x.
Constant layout and pixel shader stay the same.

- Lights: two, unrolled; light type by `lerp` instead of a branch; lights from `g_lightCtl.y` on are faded out by a
  factor of 0. With more than two active lights the state manager moves the two most important ones to the front.
- Spot: cone linear between phi and theta, falloff 1.0 (the Direct3D 9 default), no `pow`.
- Specular: viewer fixed at (0,0,-1), `LOCALVIEWER` ignored.
- Material source: one vector comparison for all four `*MATERIALSOURCE` states.
- Fog: without branches, `LINEAR` and `EXP` only (`EXP2` is treated as `EXP`); `RANGEFOGENABLE` stays.
- Texture coordinates: only for the stages in use; the other outputs are 0.

Instruction slots (fxc 10.0.26100.0, `/O3`; for 9_3 the count of the 9_x target):

| Variant | vs_4_0 | vs_4_0_level_9_3 + `FF_LEVEL_9_3` |
|---|---|---|
| `NORMAL TEX0`, lit | 234 | 224 |
| `NORMAL DIFFUSE TEX0`, lit | 234 | 226 |
| `NORMAL DIFFUSE SPECULAR TEX0 TEX1`, lit | 236 | 227 |
| `NORMAL DIFFUSE TEX0`, lit, `FF_NUM_STAGES=1` | 234 | 213 |
| `NORMAL DIFFUSE TEX0`, lit, `FF_NUM_STAGES=3` | 234 | 238 |
| `DIFFUSE TEX0`, `FF_NO_LIGHTING` | 62 | 67 |
| `NORMAL TEX0`, `FF_NO_LIGHTING FF_NO_FOG` | 53 | 60 |
| `RHW DIFFUSE TEX0` | 37 | 42 |

| Variant | ps_4_0 | ps_4_0_level_9_3 + `FF_LEVEL_9_3` |
|---|---|---|
| `FF_NUM_STAGES=1` | 106 | 86 (1 tex, 85 arith) |
| `FF_NUM_STAGES=2` | 171 | 147 (2 tex, 145 arith) |
| `FF_NUM_STAGES=3` | 237 | 207 (3 tex, 204 arith) |
| `FF_NUM_STAGES=2 FF_NO_FOG` | 169 | 146 (2 tex, 144 arith) |

## How the state manager fills the constants

Instead of passing `SetRenderState`, `SetTextureStageState`, `SetTransform`, `SetLight` and `SetMaterial` on to
Direct3D 9, the state manager writes into a CPU copy of `FFTransforms` and `FFState` and sets a dirty bit per block
(`ff/FFTranslator.h` does this for the bridge):

| Direct3D 9 call | Field |
|---|---|
| `SetTransform(WORLD/VIEW/PROJECTION)` | `g_world`, `g_worldView`, `g_worldViewProj` (multiplied at draw time) |
| `SetTransform(TEXTUREn)` and `TEXTURETRANSFORMFLAGS` | `g_texMat[2n..2n+1]` (columns 0 and 1), `g_stageTex[n].y` |
| `SetTextureStageState(n, COLOROP/COLORARG1/2)` | `g_stageColor[n]` (D3DTOP and D3DTA mapped to `FF_OP_*` and `FF_ARG_*`) |
| `SetTextureStageState(n, ALPHAOP/ALPHAARG1/2)` | `g_stageAlpha[n]` |
| `SetTextureStageState(n, TEXCOORDINDEX)` | `g_stageTex[n].x` (index 0/1 or a `TCI_*` flag) |
| `SetRenderState(TEXTUREFACTOR)` | `g_tfactor` |
| `SetRenderState(ALPHATESTENABLE/ALPHAFUNC/ALPHAREF)` | `g_alphaTest.xy`, `g_alphaRef.x = ref/255` |
| `SetRenderState(FOG*)`, `RANGEFOGENABLE` | `g_fogMode`, `g_fogColor`, `g_fogParams` (w = 1/(end-start)) |
| `SetRenderState(LIGHTING/SPECULARENABLE/LOCALVIEWER/AMBIENT/COLORVERTEX/NORMALIZENORMALS)` | `g_lightCtl`, `g_globalAmbient`, `g_alphaTest.zw` |
| `SetRenderState(*MATERIALSOURCE)` | `g_matSource` |
| `SetMaterial` | `g_mat*`, power in `g_matSpecular.w` |
| `SetLight` and `LightEnable` | active lights packed into `g_lights[0..3]`, position and direction in camera space, `g_lightCtl.y` = count |

At draw time the dirty blocks are uploaded (b0 per object, b1 only on change), the variant is chosen from the vertex
layout and the switches, and blend, depth and rasteriser state go to the pipeline cache.
