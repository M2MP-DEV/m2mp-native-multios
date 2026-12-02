// SPDX-License-Identifier: MIT
// ff_translator_test - unit test of the DX9 -> RHI fixed-function translator.
// Runs on every OS; on Windows it also checks Dx9Enums.h against d3d9types.h.
#include "../ff/FFTranslator.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9types.h>
namespace dx = rhi::dx9;
static_assert(dx::RS_ZENABLE == D3DRS_ZENABLE && dx::RS_ALPHABLENDENABLE == D3DRS_ALPHABLENDENABLE);
static_assert(dx::RS_FOGCOLOR == D3DRS_FOGCOLOR && dx::RS_TEXTUREFACTOR == D3DRS_TEXTUREFACTOR);
static_assert(dx::RS_LIGHTING == D3DRS_LIGHTING && dx::RS_COLORVERTEX == D3DRS_COLORVERTEX);
static_assert(dx::RS_EMISSIVEMATERIALSOURCE == D3DRS_EMISSIVEMATERIALSOURCE && dx::RS_COLORWRITEENABLE == D3DRS_COLORWRITEENABLE);
static_assert(dx::RS_BLENDOP == D3DRS_BLENDOP && dx::RS_SCISSORTESTENABLE == D3DRS_SCISSORTESTENABLE);
static_assert(dx::RS_SLOPESCALEDEPTHBIAS == D3DRS_SLOPESCALEDEPTHBIAS && dx::RS_DEPTHBIAS == D3DRS_DEPTHBIAS);
static_assert(dx::RS_SEPARATEALPHABLENDENABLE == D3DRS_SEPARATEALPHABLENDENABLE && dx::RS_BLENDOPALPHA == D3DRS_BLENDOPALPHA);
static_assert(dx::RS_STENCILWRITEMASK == D3DRS_STENCILWRITEMASK && dx::RS_RANGEFOGENABLE == D3DRS_RANGEFOGENABLE);
static_assert(dx::RS_FOGVERTEXMODE == D3DRS_FOGVERTEXMODE && dx::RS_NORMALIZENORMALS == D3DRS_NORMALIZENORMALS);
static_assert(dx::TSS_TEXCOORDINDEX == D3DTSS_TEXCOORDINDEX && dx::TSS_TEXTURETRANSFORMFLAGS == D3DTSS_TEXTURETRANSFORMFLAGS);
static_assert(dx::TSS_ALPHAARG2 == D3DTSS_ALPHAARG2 && dx::SAMP_MAXANISOTROPY == D3DSAMP_MAXANISOTROPY);
static_assert(dx::SAMP_MIPFILTER == D3DSAMP_MIPFILTER && dx::SAMP_BORDERCOLOR == D3DSAMP_BORDERCOLOR);
static_assert(dx::TOP_BLENDDIFFUSEALPHA == D3DTOP_BLENDDIFFUSEALPHA && dx::TOP_MODULATEINVALPHA_ADDCOLOR == D3DTOP_MODULATEINVALPHA_ADDCOLOR);
static_assert(dx::TOP_MODULATEALPHA_ADDCOLOR == D3DTOP_MODULATEALPHA_ADDCOLOR && dx::TOP_ADD == D3DTOP_ADD);
static_assert(dx::TA_TFACTOR == D3DTA_TFACTOR && dx::TA_CURRENT == D3DTA_CURRENT && dx::TA_DIFFUSE == D3DTA_DIFFUSE);
static_assert(dx::TSS_TCI_CAMERASPACEPOSITION == D3DTSS_TCI_CAMERASPACEPOSITION && dx::TSS_TCI_CAMERASPACEREFLECTIONVECTOR == D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR);
static_assert(dx::BLEND_INVBLENDFACTOR == D3DBLEND_INVBLENDFACTOR && dx::BLEND_INVDESTCOLOR == D3DBLEND_INVDESTCOLOR);
static_assert(dx::CMP_ALWAYS == D3DCMP_ALWAYS && dx::CULL_CCW == D3DCULL_CCW && dx::FILL_WIREFRAME == D3DFILL_WIREFRAME);
static_assert(dx::SOP_DECR == D3DSTENCILOP_DECR && dx::PT_TRIANGLEFAN == D3DPT_TRIANGLEFAN && dx::TEXF_ANISOTROPIC == D3DTEXF_ANISOTROPIC);
static_assert(dx::TADDRESS_BORDER == D3DTADDRESS_BORDER && dx::FOG_LINEAR == D3DFOG_LINEAR && dx::LIGHT_DIRECTIONAL == D3DLIGHT_DIRECTIONAL);
static_assert(dx::TS_WORLD == D3DTS_WORLDMATRIX(0) && dx::TS_TEXTURE0 == D3DTS_TEXTURE0 && dx::TS_PROJECTION == D3DTS_PROJECTION);
static_assert(dx::FVF_XYZRHW == D3DFVF_XYZRHW && dx::FVF_POSITION_MASK == D3DFVF_POSITION_MASK && dx::FVF_SPECULAR == D3DFVF_SPECULAR);
static_assert(dx::FVF_TEXCOUNT_MASK == D3DFVF_TEXCOUNT_MASK && dx::FVF_PSIZE == D3DFVF_PSIZE);
static_assert(sizeof(dx::Light) == sizeof(D3DLIGHT9) && sizeof(dx::Material) == sizeof(D3DMATERIAL9));
static_assert(offsetof(dx::Light, phi) == offsetof(D3DLIGHT9, Phi) && offsetof(dx::Light, range) == offsetof(D3DLIGHT9, Range));
#endif

using namespace rhi;
using namespace rhi::dx9;
using namespace rhi::ff;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)
static bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

// clip position of a point through a transposed (column-major) matrix: mul(float4(p,1), M)
static void Transform(const Float4x4& t, float x, float y, float z, float out[4])
{
	for (int j = 0; j < 4; ++j)
		out[j] = x * t.m[j * 4 + 0] + y * t.m[j * 4 + 1] + z * t.m[j * 4 + 2] + t.m[j * 4 + 3];
}

int main()
{
	// --- layouts
	const uint8_t ui = LayoutFromFVF(FVF_XYZRHW | FVF_DIFFUSE | (1 << FVF_TEXCOUNT_SHIFT));
	CHECK(ui == (kLayoutRHW | kLayoutDiffuse | (1 << kLayoutTexShift)));
	const LayoutInfo& L = GetLayout(ui);
	CHECK(L.count == 3 && L.stride == 28 && L.attributes[1].offset == 16 && L.attributes[2].offset == 20);
	CHECK(L.attributes[1].format == VertexFormat::Color_BGRA8);
	const uint8_t terrain = LayoutFromFVF(FVF_XYZ | FVF_NORMAL | (2 << FVF_TEXCOUNT_SHIFT));
	CHECK(GetLayout(terrain).stride == 40 && GetLayout(terrain).attributes[3].offset == 32);
	CHECK(LayoutFromFVF(0x006) == kLayoutInvalid);  // XYZB1

	// --- the client's default state (CStateManager::SetDefaultState, abridged)
	FFTranslator t;
	t.SetRenderState(RS_CULLMODE, CULL_CW);
	t.SetRenderState(RS_ALPHABLENDENABLE, 0);
	t.SetRenderState(RS_SRCBLEND, BLEND_SRCALPHA);
	t.SetRenderState(RS_DESTBLEND, BLEND_INVSRCALPHA);
	t.SetRenderState(RS_LIGHTING, 0);
	t.SetTextureStageState(0, TSS_COLOROP, TOP_MODULATE);
	t.SetFVF(FVF_XYZRHW | FVF_DIFFUSE | (1 << FVF_TEXCOUNT_SHIFT));
	t.SetViewport(0, 0, 800, 600, 0, 1);

	PipelineKey k1 = t.Key(PT_TRIANGLESTRIP);
	CHECK(k1.cull == uint8_t(CullMode::Front));
	CHECK(k1.blendEnable == 0 && k1.srcBlend == uint8_t(Blend::One));
	CHECK(k1.stages == 1 && k1.layout == ui && k1.topology == uint8_t(PrimitiveTopology::TriangleStrip));
	CHECK(k1.depthTest == 1 && k1.depthFunc == uint8_t(CompareFunc::LessEqual));
	CHECK((t.DirtyMask() & D_PIPELINE) == 0);

	// D3D9 float-bit depth bias reaches the rasterizer and is reset with the state.
	float depthBias = -0.00001f;
	uint32_t depthBiasBits;
	std::memcpy(&depthBiasBits, &depthBias, sizeof(depthBiasBits));
	t.SetRenderState(RS_DEPTHBIAS, depthBiasBits);
	CHECK(t.DirtyMask() & D_PIPELINE);
	PipelineKey biased = t.Key(PT_TRIANGLESTRIP);
	CHECK(biased.depthBias < 0 && biased.Hash() != k1.Hash());
	PipelineDesc biasedDesc;
	ToPipelineDesc(biased, biasedDesc);
	CHECK(biasedDesc.raster.depthBias == biased.depthBias);
	float slopeBias = -1.0f;
	uint32_t slopeBiasBits;
	std::memcpy(&slopeBiasBits, &slopeBias, sizeof(slopeBiasBits));
	t.SetRenderState(RS_SLOPESCALEDEPTHBIAS, slopeBiasBits);
	CHECK(Near(t.Key(PT_TRIANGLESTRIP).slopeScaledDepthBias, slopeBias));
	t.SetRenderState(RS_SLOPESCALEDEPTHBIAS, 0);
	t.SetRenderState(RS_DEPTHBIAS, 0);
	CHECK(t.Key(PT_TRIANGLESTRIP).Hash() == k1.Hash());

	// blending on: new key
	t.SetRenderState(RS_ALPHABLENDENABLE, 1);
	CHECK(t.DirtyMask() & D_PIPELINE);
	PipelineKey k2 = t.Key(PT_TRIANGLESTRIP);
	CHECK(k2.blendEnable && k2.srcBlend == uint8_t(Blend::SrcAlpha) && k2.dstBlend == uint8_t(Blend::InvSrcAlpha));
	CHECK(k2.srcBlendAlpha == k2.srcBlend && k2.Hash() != k1.Hash());

	// a stage op change is only a constant change
	t.State();
	t.SetTextureStageState(0, TSS_COLOROP, TOP_SELECTARG1);
	CHECK((t.DirtyMask() & D_PIPELINE) == 0 && (t.DirtyMask() & D_FFSTATE));
	CHECK(t.Key(PT_TRIANGLESTRIP).Hash() == k2.Hash());
	CHECK(t.State().stageColor[0].x == 1);  // FF_OP_SELECTARG1

	// enabling stage 1 changes the stage count
	t.SetTextureStageState(1, TSS_COLOROP, TOP_MODULATE);
	CHECK(t.DirtyMask() & D_PIPELINE);
	CHECK(t.Key(PT_TRIANGLESTRIP).stages == 2);
	t.SetTextureStageState(1, TSS_COLOROP, TOP_DISABLE);
	CHECK(t.Key(PT_TRIANGLESTRIP).Hash() == k2.Hash());

	// fans become lists
	CHECK(t.Key(PT_TRIANGLEFAN).topology == uint8_t(PrimitiveTopology::TriangleList));
	CHECK(FFTranslator::VertexCount(PT_TRIANGLEFAN, 4) == 6 && FFTranslator::VertexCount(PT_TRIANGLELIST, 2) == 6);

	// --- RHW ortho: pixel corners map to the clip corners
	{
		const FFTransformsCB& tr = t.Transforms();
		float c[4];
		Transform(tr.worldViewProj, 0, 0, 0.5f, c);
		CHECK(Near(c[0], -1) && Near(c[1], 1) && Near(c[2], 0.5f) && Near(c[3], 1));
		Transform(tr.worldViewProj, 800, 600, 0, c);
		CHECK(Near(c[0], 1) && Near(c[1], -1));
		CHECK(Near(tr.halfPixel.x, 1.0f / 800) && Near(tr.halfPixel.y, -1.0f / 600));
	}

	// --- 3D: world translation shows up in the transposed matrix
	{
		t.SetFVF(FVF_XYZ | FVF_NORMAL | (1 << FVF_TEXCOUNT_SHIFT));
		CHECK(t.DirtyMask() & D_TRANSFORM);
		float world[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 1,2,3,1 };
		float proj[16] = { 2,0,0,0, 0,2,0,0, 0,0,1,0, 0,0,0,1 };
		t.SetTransform(TS_WORLD, world);
		t.SetTransform(TS_PROJECTION, proj);
		const FFTransformsCB& tr = t.Transforms();
		CHECK(Near(tr.world.m[3], 1) && Near(tr.world.m[7], 2) && Near(tr.world.m[11], 3));
		float c[4];
		Transform(tr.worldViewProj, 1, 1, 1, c);   // (2,3,4) * proj
		CHECK(Near(c[0], 4) && Near(c[1], 6) && Near(c[2], 4) && Near(c[3], 1));
	}

	// --- constants
	{
		t.SetRenderState(RS_TEXTUREFACTOR, 0x80FF0000);
		t.SetRenderState(RS_ALPHATESTENABLE, 1);
		t.SetRenderState(RS_ALPHAREF, 0x80);
		t.SetRenderState(RS_ALPHAFUNC, CMP_GREATER);
		t.SetTextureStageState(0, TSS_TEXCOORDINDEX, TSS_TCI_CAMERASPACEPOSITION);
		t.SetTextureStageState(0, TSS_TEXTURETRANSFORMFLAGS, TTFF_COUNT2);
		Light l{};
		l.type = LIGHT_DIRECTIONAL; l.direction = { 0, -1, 0 }; l.diffuse = { 1, 1, 1, 1 };
		t.SetLight(0, l); t.SetLight(2, l);
		t.LightEnable(0, true); t.LightEnable(2, true);
		t.SetRenderState(RS_LIGHTING, 1);
		const FFStateCB& s = t.State();
		CHECK(Near(s.tfactor.x, 1) && Near(s.tfactor.y, 0) && Near(s.tfactor.w, 128 / 255.0f));
		CHECK(s.alphaTest.x == 1 && s.alphaTest.y == int32_t(CMP_GREATER) && Near(s.alphaRef.x, 128 / 255.0f));
		CHECK(s.stageTex[0].x == 2 && s.stageTex[0].y == 1);
		CHECK(s.lightCtl.x == 1 && s.lightCtl.y == 2 && s.lights[1].type.x == int32_t(LIGHT_DIRECTIONAL));
		CHECK(Near(s.lights[0].directionVS.y, -1));
		CHECK(t.Key(PT_TRIANGLELIST).Hash() != 0);
	}

	// --- fog
	// The terrain uses vertex fog; table fog must also reach the same shader state.
	{
		float nearDistance = 1200.0f, farDistance = 4500.0f;
		uint32_t nearBits, farBits;
		std::memcpy(&nearBits, &nearDistance, sizeof(nearBits));
		std::memcpy(&farBits, &farDistance, sizeof(farBits));
		t.SetRenderState(RS_FOGENABLE, 1);
		t.SetRenderState(RS_FOGVERTEXMODE, FOG_LINEAR);
		t.SetRenderState(RS_RANGEFOGENABLE, 1);
		t.SetRenderState(RS_FOGSTART, nearBits);
		t.SetRenderState(RS_FOGEND, farBits);
		const FFStateCB& vertexFog = t.State();
		CHECK(vertexFog.fogMode.x == int32_t(FOG_LINEAR) && vertexFog.fogMode.y == 1 && vertexFog.fogMode.z == 1);
		CHECK(Near(vertexFog.fogParams.x, nearDistance) && Near(vertexFog.fogParams.y, farDistance));
		CHECK(Near(vertexFog.fogParams.w, 1.0f / (farDistance - nearDistance)));
		t.SetRenderState(RS_FOGTABLEMODE, FOG_EXP);
		CHECK(t.State().fogMode.x == int32_t(FOG_EXP));
		t.SetRenderState(RS_FOGTABLEMODE, FOG_NONE);
		CHECK(t.State().fogMode.x == int32_t(FOG_LINEAR));
	}

	// --- samplers
	{
		t.SetSamplerState(0, SAMP_MINFILTER, TEXF_LINEAR);
		t.SetSamplerState(0, SAMP_MAGFILTER, TEXF_LINEAR);
		t.SetSamplerState(0, SAMP_MIPFILTER, TEXF_NONE);
		t.SetSamplerState(0, SAMP_ADDRESSU, TADDRESS_CLAMP);
		SamplerKey sk = t.Sampler(0);
		CHECK(sk.noMips == 1 && sk.u == uint8_t(AddressMode::Clamp) && sk.v == uint8_t(AddressMode::Wrap));
		SamplerDesc sd; ToSamplerDesc(sk, sd);
		CHECK(sd.maxLod == 0.0f && sd.minFilter == Filter::Linear);
		t.SetSamplerState(0, SAMP_MIPFILTER, TEXF_LINEAR);
		CHECK(t.Sampler(0).Hash() != sk.Hash());
	}

	// --- pipeline desc
	{
		PipelineDesc pd; ToPipelineDesc(t.Key(PT_TRIANGLELIST), pd);
		CHECK(pd.layout.attributes.size() == 3 && pd.layout.strides[0] == 32);
		CHECK(pd.blend.enable && pd.raster.cull == CullMode::Front && pd.ffStages == 1);
	}

	std::printf(g_fail ? "FAIL (%d)\n" : "OK\n", g_fail);
	return g_fail ? 1 : 0;
}
