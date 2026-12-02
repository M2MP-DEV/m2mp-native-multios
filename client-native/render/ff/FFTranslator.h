// SPDX-License-Identifier: MIT
// FFTranslator.h - translates the Direct3D 9 fixed-function state mirror into
// RHI objects.
//
// The CStateManager keeps its DX9 signatures. Every Set* that changes a value is
// forwarded here; the translator keeps its own small copy of the states it reads,
// sets dirty bits per group and builds at draw time:
//   - a PipelineKey (blend, depth, raster, topology, vertex layout, stage count,
//     target formats), hashed and cached by the caller;
//   - a SamplerKey per stage;
//   - the uber-shader constants FFTransforms (b0) and FFState (b1), see
//     shaders/ff_common.hlsli. Matrices are uploaded transposed (HLSL default
//     column_major, D3D9 row vectors: mul(v, M) stays as in D3D9).
// No D3D headers: the numbers come from Dx9Enums.h, so this builds on every OS.
#pragma once

#include "../RHI.h"
#include "Dx9Enums.h"

#include <cstring>

namespace rhi::ff
{
	// ------------------------------------------------------------ constant blocks (std140 layout)

	struct Float4 { float x = 0, y = 0, z = 0, w = 0; };
	struct Int4 { int32_t x = 0, y = 0, z = 0, w = 0; };
	struct Float4x4 { float m[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 }; };

	constexpr uint32_t kMaxLights = 4;
	constexpr uint32_t kMaxStages = 3;

	struct FFLightCB
	{
		Float4 diffuse, specular, ambient;
		Float4 positionVS;   // w: range
		Float4 directionVS;  // w: falloff
		Float4 attenuation;
		Float4 spot;         // x: cos(theta/2), y: cos(phi/2)
		Int4 type;
	};

	struct FFTransformsCB
	{
		Float4x4 world, worldView, worldViewProj;  // transposed for HLSL column_major
		Float4 texMat[kMaxStages * 2];
		Float4 halfPixel;    // xy: D3D9 pixel-center offset in clip space (1/w, -1/h)
	};

	struct FFStateCB
	{
		Float4 matDiffuse, matAmbient, matSpecular, matEmissive;
		Float4 globalAmbient, tfactor, fogColor, fogParams, alphaRef;
		Int4 fogMode, lightCtl, matSource, alphaTest;
		Int4 stageColor[kMaxStages], stageAlpha[kMaxStages], stageTex[kMaxStages];
		FFLightCB lights[kMaxLights];
	};

	static_assert(sizeof(FFTransformsCB) == 3 * 64 + 7 * 16);
	static_assert(sizeof(FFStateCB) == 13 * 16 + 9 * 16 + kMaxLights * 128);

	// ------------------------------------------------------------ keys

	// Vertex layout id from an FVF: bit0 XYZRHW, bit1 NORMAL, bit2 DIFFUSE,
	// bit3 SPECULAR, bits4-5 texture sets (0..2), bit6 PSIZE (offsets only).
	// The shader variant uses (id & kLayoutShaderMask).
	constexpr uint8_t kLayoutRHW = 1, kLayoutNormal = 2, kLayoutDiffuse = 4, kLayoutSpecular = 8;
	constexpr uint8_t kLayoutTexShift = 4, kLayoutPSize = 64, kLayoutShaderMask = 0x3F;
	constexpr uint8_t kLayoutInvalid = 0xFF;
	uint8_t LayoutFromFVF(uint32_t fvf);

	// Attributes in shader input order (position, normal, color0, color1, uv0, uv1).
	struct LayoutInfo
	{
		VertexAttribute attributes[6];
		uint8_t count = 0;
		uint16_t stride = 0;
	};
	const LayoutInfo& GetLayout(uint8_t layoutId);

	// Pipeline key: everything that needs a different pipeline object. POD,
	// zero-initialised so the hash over the bytes is stable.
	struct PipelineKey
	{
		uint8_t layout = 0, stages = 1, topology = uint8_t(PrimitiveTopology::TriangleList), fill = 0;
		uint8_t blendEnable = 0, srcBlend = 0, dstBlend = 0, blendOp = 0;
		uint8_t srcBlendAlpha = 0, dstBlendAlpha = 0, blendOpAlpha = 0, writeMask = 0xF;
		uint8_t depthTest = 1, depthWrite = 1, depthFunc = 0, cull = 0;
		uint8_t stencil = 0, stencilFunc = 0, stencilFail = 0, stencilDepthFail = 0;
		uint8_t stencilPass = 0, stencilRead = 0xFF, stencilWrite = 0xFF, colorFormat = 0;
		uint8_t depthFormat = 0, hasDepth = 1, scissor = 0, sampleCount = 1;
		int32_t depthBias = 0;
		float slopeScaledDepthBias = 0;

		bool operator==(const PipelineKey& o) const { return std::memcmp(this, &o, sizeof(*this)) == 0; }
		uint64_t Hash() const;
	};
	static_assert(sizeof(PipelineKey) == 36);

	// Fills desc (shaders left empty: the backend picks the uber-shader variant
	// from fixedFunction / the layout id).
	void ToPipelineDesc(const PipelineKey& key, PipelineDesc& desc);

	struct SamplerKey
	{
		uint8_t minFilter = 0, magFilter = 0, mipFilter = 0, noMips = 0;
		uint8_t u = 0, v = 0, w = 0, maxAnisotropy = 1;
		float mipLodBias = 0;
		uint32_t border = 0;

		bool operator==(const SamplerKey& o) const { return std::memcmp(this, &o, sizeof(*this)) == 0; }
		uint64_t Hash() const;
	};
	void ToSamplerDesc(const SamplerKey& key, SamplerDesc& desc);

	// ------------------------------------------------------------ translator

	enum Dirty : uint32_t
	{
		D_PIPELINE = 1, D_FFSTATE = 2, D_TRANSFORM = 4, D_LIGHTS = 8, D_TEXTURE = 16, D_TARGET = 32,
		D_ALL = 63,
	};

	struct Stats
	{
		uint32_t unsupportedTexOp = 0;     // ops outside the uber-shader set (mapped to MODULATE)
		uint32_t unsupportedFVF = 0;       // FVFs without a layout
		uint32_t triangleFans = 0;
	};

	class FFTranslator
	{
	public:
		FFTranslator() { Reset(); }

		// D3D9 device defaults (what a fresh device reports before the client's SetDefaultState).
		void Reset();

		void SetRenderState(uint32_t state, uint32_t value);
		void SetTextureStageState(uint32_t stage, uint32_t type, uint32_t value);
		void SetSamplerState(uint32_t stage, uint32_t type, uint32_t value);
		void SetTransform(uint32_t type, const float* m16);
		void SetMaterial(const dx9::Material& m);
		void SetLight(uint32_t index, const dx9::Light& l);
		void LightEnable(uint32_t index, bool on);
		void SetFVF(uint32_t fvf);
		void SetViewport(float x, float y, float w, float h, float minZ, float maxZ);
		void SetTargetFormats(Format color, Format depth, bool hasDepth, bool hasColorAlpha = true);

		// Draw time. Builds the key for the D3D9 primitive type (fans become lists).
		const PipelineKey& Key(uint32_t d3dPrimitiveType);
		SamplerKey Sampler(uint32_t stage) const;
		const FFTransformsCB& Transforms();   // rebuilt when D_TRANSFORM is set
		const FFStateCB& State();              // rebuilt when D_FFSTATE | D_LIGHTS is set
		Viewport GetViewport() const { return m_viewport; }

		uint32_t DirtyMask() const { return m_dirty; }
		void ClearDirty(uint32_t bits) { m_dirty &= ~bits; }
		void MarkDirty(uint32_t bits) { m_dirty |= bits; }
		const Stats& GetStats() const { return m_stats; }
		uint32_t RenderState(uint32_t s) const { return s < 256 ? m_rs[s] : 0; }

		// Vertex count of a D3D9 draw (fan: vertex count of the fan itself).
		static uint32_t VertexCount(uint32_t d3dPrimitiveType, uint32_t primitiveCount);

	private:
		void BuildTransforms();
		void BuildState();
		void SetMatrix(Float4x4& dst, const float* rowMajor);

		uint32_t m_rs[256]{};
		uint32_t m_tss[kMaxStages][32]{};
		uint32_t m_samp[8][16]{};
		float m_world[16], m_view[16], m_proj[16], m_tex[kMaxStages][16];
		dx9::Material m_material{};
		dx9::Light m_lights[8]{};
		uint8_t m_lightOn = 0;
		uint32_t m_fvf = dx9::FVF_XYZ;
		Viewport m_viewport{ 0, 0, 800, 600, 0, 1 };
		Format m_colorFormat = Format::BGRA8_UNorm, m_depthFormat = Format::D24_UNorm_S8_UInt;
		bool m_hasDepth = true;
		bool m_hasColorAlpha = true;

		uint32_t m_dirty = D_ALL;
		uint32_t m_keyPrimType = 0;
		PipelineKey m_key{};
		FFTransformsCB m_transforms{};
		FFStateCB m_state{};
		Stats m_stats{};
	};
}
