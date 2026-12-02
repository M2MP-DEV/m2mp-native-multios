// SPDX-License-Identifier: MIT
// FFTranslator.cpp - see FFTranslator.h.
#include "FFTranslator.h"

#include <algorithm>
#include <cmath>

namespace rhi::ff
{
	using namespace rhi::dx9;

	namespace
	{
		// shader numbers, see shaders/ff_common.hlsli
		enum { FF_OP_DISABLE, FF_OP_SELECTARG1, FF_OP_SELECTARG2, FF_OP_MODULATE, FF_OP_ADD, FF_OP_MODULATEALPHA_ADDCOLOR, FF_OP_MODULATEINVALPHA_ADDCOLOR, FF_OP_BLENDDIFFUSEALPHA };
		enum { FF_ARG_CURRENT, FF_ARG_DIFFUSE, FF_ARG_TEXTURE, FF_ARG_TFACTOR };
		enum { FF_TCI_SET0, FF_TCI_SET1, FF_TCI_CAMERAPOS, FF_TCI_REFLECTION };

		float AsFloat(uint32_t v) { float f; std::memcpy(&f, &v, 4); return f; }

		Float4 Color(uint32_t argb)
		{
			return { float((argb >> 16) & 0xFF) / 255.0f, float((argb >> 8) & 0xFF) / 255.0f, float(argb & 0xFF) / 255.0f, float(argb >> 24) / 255.0f };
		}
		Float4 Color(const ColorValue& c) { return { c.r, c.g, c.b, c.a }; }

		void Mul(const float* a, const float* b, float* out) // row-major 4x4, out = a * b
		{
			// summed in double: world and view carry large opposite translations whose float sum would round
			// differently with every camera turn (vertices shaking far from the map origin)
			float r[16];
			for (int i = 0; i < 4; ++i)
				for (int j = 0; j < 4; ++j)
					r[i * 4 + j] = float(double(a[i * 4 + 0]) * b[0 * 4 + j] + double(a[i * 4 + 1]) * b[1 * 4 + j] +
						double(a[i * 4 + 2]) * b[2 * 4 + j] + double(a[i * 4 + 3]) * b[3 * 4 + j]);
			std::memcpy(out, r, sizeof(r));
		}

		void Identity(float* m) { static const float I[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 }; std::memcpy(m, I, sizeof(I)); }

		Blend ToBlend(uint32_t b)
		{
			switch (b)
			{
			case BLEND_ZERO: return Blend::Zero;
			case BLEND_SRCCOLOR: return Blend::SrcColor;
			case BLEND_INVSRCCOLOR: return Blend::InvSrcColor;
			case BLEND_SRCALPHA: case BLEND_BOTHSRCALPHA: return Blend::SrcAlpha;
			case BLEND_INVSRCALPHA: case BLEND_BOTHINVSRCALPHA: return Blend::InvSrcAlpha;
			case BLEND_DESTALPHA: return Blend::DestAlpha;
			case BLEND_INVDESTALPHA: return Blend::InvDestAlpha;
			case BLEND_DESTCOLOR: return Blend::DestColor;
			case BLEND_INVDESTCOLOR: return Blend::InvDestColor;
			case BLEND_BLENDFACTOR: return Blend::BlendFactor;
			case BLEND_INVBLENDFACTOR: return Blend::InvBlendFactor;
			default: return Blend::One;
			}
		}

		BlendOp ToBlendOp(uint32_t o)
		{
			switch (o)
			{
			case BLENDOP_SUBTRACT: return BlendOp::Subtract;
			case BLENDOP_REVSUBTRACT: return BlendOp::RevSubtract;
			case BLENDOP_MIN: return BlendOp::Min;
			case BLENDOP_MAX: return BlendOp::Max;
			default: return BlendOp::Add;
			}
		}

		CompareFunc ToCompare(uint32_t c)
		{
			return (c >= CMP_NEVER && c <= CMP_ALWAYS) ? CompareFunc(c - 1) : CompareFunc::Always;
		}

		StencilOp ToStencilOp(uint32_t s)
		{
			return (s >= SOP_KEEP && s <= SOP_DECR) ? StencilOp(s - 1) : StencilOp::Keep;
		}

		Filter ToFilter(uint32_t f)
		{
			return f == TEXF_ANISOTROPIC ? Filter::Anisotropic : f == TEXF_LINEAR ? Filter::Linear : Filter::Point;
		}

		AddressMode ToAddress(uint32_t a)
		{
			switch (a)
			{
			case TADDRESS_MIRROR: case TADDRESS_MIRRORONCE: return AddressMode::Mirror;
			case TADDRESS_CLAMP: return AddressMode::Clamp;
			case TADDRESS_BORDER: return AddressMode::Border;
			default: return AddressMode::Wrap;
			}
		}

		uint64_t Fnv1a(const void* p, size_t n)
		{
			uint64_t h = 1469598103934665603ull;
			for (size_t i = 0; i < n; ++i) { h ^= static_cast<const uint8_t*>(p)[i]; h *= 1099511628211ull; }
			return h;
		}

		struct LayoutTable
		{
			LayoutInfo info[128];
			LayoutTable()
			{
				for (uint32_t id = 0; id < 128; ++id)
				{
					LayoutInfo& L = info[id];
					uint16_t off = 0;
					auto add = [&](VertexSemantic s, VertexFormat f, uint16_t size) { L.attributes[L.count++] = { s, f, off, 0 }; off += size; };
					if (id & kLayoutRHW) add(VertexSemantic::PositionT, VertexFormat::Float4, 16);
					else add(VertexSemantic::Position, VertexFormat::Float3, 12);
					if (id & kLayoutNormal) add(VertexSemantic::Normal, VertexFormat::Float3, 12);
					if (id & kLayoutPSize) off += 4;
					if (id & kLayoutDiffuse) add(VertexSemantic::Color0, VertexFormat::Color_BGRA8, 4);
					if (id & kLayoutSpecular) add(VertexSemantic::Color1, VertexFormat::Color_BGRA8, 4);
					const uint32_t tex = (id >> kLayoutTexShift) & 3;
					if (tex >= 1) add(VertexSemantic::TexCoord0, VertexFormat::Float2, 8);
					if (tex >= 2) add(VertexSemantic::TexCoord1, VertexFormat::Float2, 8);
					L.stride = off;
				}
			}
		};
	}

	// ------------------------------------------------------------ layouts and keys

	uint8_t LayoutFromFVF(uint32_t fvf)
	{
		uint8_t id = 0;
		const uint32_t pos = fvf & FVF_POSITION_MASK;
		if (pos == FVF_XYZRHW) id |= kLayoutRHW;
		else if (pos != FVF_XYZ) return kLayoutInvalid;   // blend weights: not used by the client
		if (fvf & FVF_NORMAL) id |= kLayoutNormal;
		if (fvf & FVF_PSIZE) id |= kLayoutPSize;
		if (fvf & FVF_DIFFUSE) id |= kLayoutDiffuse;
		if (fvf & FVF_SPECULAR) id |= kLayoutSpecular;
		const uint32_t tex = (fvf & FVF_TEXCOUNT_MASK) >> FVF_TEXCOUNT_SHIFT;
		if (tex > 2 || (fvf >> 16) != 0) return kLayoutInvalid; // only 2D sets 0 and 1
		return uint8_t(id | (tex << kLayoutTexShift));
	}

	const LayoutInfo& GetLayout(uint8_t layoutId)
	{
		static const LayoutTable table;
		return table.info[layoutId & 127];
	}

	uint64_t PipelineKey::Hash() const { return Fnv1a(this, sizeof(*this)); }
	uint64_t SamplerKey::Hash() const { return Fnv1a(this, sizeof(*this)); }

	void ToPipelineDesc(const PipelineKey& k, PipelineDesc& d)
	{
		const LayoutInfo& L = GetLayout(k.layout);
		d.layout.attributes = std::span<const VertexAttribute>(L.attributes, L.count);
		d.layout.strides = { L.stride, 0, 0, 0 };
		d.topology = PrimitiveTopology(k.topology);
		d.blend.enable = k.blendEnable != 0;
		d.blend.src = Blend(k.srcBlend); d.blend.dst = Blend(k.dstBlend); d.blend.op = BlendOp(k.blendOp);
		d.blend.srcAlpha = Blend(k.srcBlendAlpha); d.blend.dstAlpha = Blend(k.dstBlendAlpha); d.blend.opAlpha = BlendOp(k.blendOpAlpha);
		d.blend.writeMask = k.writeMask;
		d.depthStencil.depthTest = k.depthTest != 0;
		d.depthStencil.depthWrite = k.depthWrite != 0;
		d.depthStencil.depthFunc = CompareFunc(k.depthFunc);
		d.depthStencil.stencil = k.stencil != 0;
		d.depthStencil.stencilFunc = CompareFunc(k.stencilFunc);
		d.depthStencil.stencilFail = StencilOp(k.stencilFail);
		d.depthStencil.stencilDepthFail = StencilOp(k.stencilDepthFail);
		d.depthStencil.stencilPass = StencilOp(k.stencilPass);
		d.depthStencil.stencilRead = k.stencilRead;
		d.depthStencil.stencilWrite = k.stencilWrite;
		d.raster.cull = CullMode(k.cull);
		d.raster.frontCounterClockwise = false;     // D3D9: clockwise front faces
		d.raster.fill = FillMode(k.fill);
		d.raster.depthBias = k.depthBias;
		d.raster.slopeScaledDepthBias = k.slopeScaledDepthBias;
		d.raster.scissor = k.scissor != 0;
		d.colorFormat = Format(k.colorFormat);
		d.depthFormat = k.hasDepth ? Format(k.depthFormat) : Format::Unknown;
		d.sampleCount = k.sampleCount;
		d.ffLayout = uint8_t(k.layout & kLayoutShaderMask);
		d.ffStages = k.stages;
	}

	void ToSamplerDesc(const SamplerKey& k, SamplerDesc& d)
	{
		d.minFilter = Filter(k.minFilter);
		d.magFilter = Filter(k.magFilter);
		d.mipFilter = Filter(k.mipFilter);
		d.maxLod = k.noMips ? 0.0f : 1000.0f;
		d.u = AddressMode(k.u); d.v = AddressMode(k.v); d.w = AddressMode(k.w);
		d.maxAnisotropy = k.maxAnisotropy;
		d.mipLodBias = k.mipLodBias;
		const Float4 b = Color(k.border);
		d.border = { b.x, b.y, b.z, b.w };
	}

	// ------------------------------------------------------------ translator

	void FFTranslator::Reset()
	{
		std::memset(m_rs, 0, sizeof(m_rs));
		m_rs[RS_ZENABLE] = 1; m_rs[RS_FILLMODE] = FILL_SOLID; m_rs[RS_ZWRITEENABLE] = 1;
		m_rs[RS_SRCBLEND] = BLEND_ONE; m_rs[RS_DESTBLEND] = BLEND_ZERO; m_rs[RS_CULLMODE] = CULL_CCW;
		m_rs[RS_ZFUNC] = CMP_LESSEQUAL; m_rs[RS_ALPHAFUNC] = CMP_ALWAYS;
		m_rs[RS_FOGEND] = 0x3F800000; m_rs[RS_FOGDENSITY] = 0x3F800000;
		m_rs[RS_STENCILFAIL] = m_rs[RS_STENCILZFAIL] = m_rs[RS_STENCILPASS] = SOP_KEEP;
		m_rs[RS_STENCILFUNC] = CMP_ALWAYS; m_rs[RS_STENCILMASK] = m_rs[RS_STENCILWRITEMASK] = 0xFFFFFFFF;
		m_rs[RS_TEXTUREFACTOR] = 0xFFFFFFFF; m_rs[RS_CLIPPING] = 1; m_rs[RS_LIGHTING] = 1;
		m_rs[RS_COLORVERTEX] = 1; m_rs[RS_LOCALVIEWER] = 1;
		m_rs[RS_DIFFUSEMATERIALSOURCE] = 1; m_rs[RS_SPECULARMATERIALSOURCE] = 2;
		m_rs[RS_COLORWRITEENABLE] = 0xF; m_rs[RS_BLENDOP] = BLENDOP_ADD;
		m_rs[RS_SRCBLENDALPHA] = BLEND_ONE; m_rs[RS_DESTBLENDALPHA] = BLEND_ZERO; m_rs[RS_BLENDOPALPHA] = BLENDOP_ADD;

		std::memset(m_tss, 0, sizeof(m_tss));
		for (uint32_t s = 0; s < kMaxStages; ++s)
		{
			m_tss[s][TSS_COLOROP] = s == 0 ? TOP_MODULATE : TOP_DISABLE;
			m_tss[s][TSS_ALPHAOP] = s == 0 ? TOP_SELECTARG1 : TOP_DISABLE;
			m_tss[s][TSS_COLORARG1] = m_tss[s][TSS_ALPHAARG1] = TA_TEXTURE;
			m_tss[s][TSS_COLORARG2] = m_tss[s][TSS_ALPHAARG2] = TA_CURRENT;
			m_tss[s][TSS_TEXCOORDINDEX] = s;
		}
		std::memset(m_samp, 0, sizeof(m_samp));
		for (auto& s : m_samp)
		{
			s[SAMP_ADDRESSU] = s[SAMP_ADDRESSV] = s[SAMP_ADDRESSW] = TADDRESS_WRAP;
			s[SAMP_MAGFILTER] = s[SAMP_MINFILTER] = TEXF_POINT; s[SAMP_MIPFILTER] = TEXF_NONE;
			s[SAMP_MAXANISOTROPY] = 1;
		}
		Identity(m_world); Identity(m_view); Identity(m_proj);
		for (auto& t : m_tex) Identity(t);
		m_material = {};
		m_material.diffuse = m_material.ambient = { 1, 1, 1, 1 };
		std::memset(m_lights, 0, sizeof(m_lights));
		m_lightOn = 0;
		m_fvf = FVF_XYZ;
		m_dirty = D_ALL;
		m_keyPrimType = 0;
	}

	void FFTranslator::SetRenderState(uint32_t s, uint32_t v)
	{
		if (s >= 256 || m_rs[s] == v) return;
		m_rs[s] = v;
		switch (s)
		{
		case RS_ZENABLE: case RS_FILLMODE: case RS_ZWRITEENABLE: case RS_SRCBLEND: case RS_DESTBLEND:
		case RS_CULLMODE: case RS_ZFUNC: case RS_ALPHABLENDENABLE: case RS_STENCILENABLE: case RS_STENCILFAIL:
		case RS_STENCILZFAIL: case RS_STENCILPASS: case RS_STENCILFUNC: case RS_STENCILMASK: case RS_STENCILWRITEMASK:
		case RS_COLORWRITEENABLE: case RS_BLENDOP: case RS_SCISSORTESTENABLE: case RS_SEPARATEALPHABLENDENABLE:
		case RS_SRCBLENDALPHA: case RS_DESTBLENDALPHA: case RS_BLENDOPALPHA: case RS_DEPTHBIAS: case RS_SLOPESCALEDEPTHBIAS:
			m_dirty |= D_PIPELINE;
			break;
		case RS_STENCILREF:
			m_dirty |= D_TARGET;   // dynamic state, set with the pipeline
			break;
		case RS_ALPHATESTENABLE: case RS_ALPHAREF: case RS_ALPHAFUNC: case RS_FOGENABLE: case RS_SPECULARENABLE:
		case RS_FOGCOLOR: case RS_FOGTABLEMODE: case RS_FOGSTART: case RS_FOGEND: case RS_FOGDENSITY:
		case RS_RANGEFOGENABLE: case RS_TEXTUREFACTOR: case RS_LIGHTING: case RS_AMBIENT: case RS_FOGVERTEXMODE:
		case RS_COLORVERTEX: case RS_LOCALVIEWER: case RS_NORMALIZENORMALS: case RS_DIFFUSEMATERIALSOURCE:
		case RS_SPECULARMATERIALSOURCE: case RS_AMBIENTMATERIALSOURCE: case RS_EMISSIVEMATERIALSOURCE:
			m_dirty |= D_FFSTATE;
			break;
		default:
			break; // DITHER, LASTPIXEL, CLIPPING, WRAP*, ...: no effect on the RHI path
		}
	}

	void FFTranslator::SetTextureStageState(uint32_t stage, uint32_t t, uint32_t v)
	{
		if (stage >= kMaxStages || t >= 32 || m_tss[stage][t] == v) return;
		const bool wasOff = m_tss[stage][TSS_COLOROP] == TOP_DISABLE;
		m_tss[stage][t] = v;
		m_dirty |= D_FFSTATE;
		if (t == TSS_COLOROP && wasOff != (v == TOP_DISABLE)) m_dirty |= D_PIPELINE; // active stage count
	}

	void FFTranslator::SetSamplerState(uint32_t stage, uint32_t t, uint32_t v)
	{
		if (stage >= 8 || t >= 16 || m_samp[stage][t] == v) return;
		m_samp[stage][t] = v;
		m_dirty |= D_TEXTURE;
	}

	void FFTranslator::SetTransform(uint32_t type, const float* m)
	{
		if (type == TS_WORLD) std::memcpy(m_world, m, 64);
		else if (type == TS_VIEW) { std::memcpy(m_view, m, 64); m_dirty |= D_LIGHTS; }
		else if (type == TS_PROJECTION) std::memcpy(m_proj, m, 64);
		else if (type >= TS_TEXTURE0 && type < TS_TEXTURE0 + kMaxStages) std::memcpy(m_tex[type - TS_TEXTURE0], m, 64);
		else return;
		m_dirty |= D_TRANSFORM;
	}

	void FFTranslator::SetMaterial(const Material& m) { m_material = m; m_dirty |= D_FFSTATE; }

	void FFTranslator::SetLight(uint32_t i, const Light& l)
	{
		if (i >= 8) return;
		m_lights[i] = l;
		if (m_lightOn & (1u << i)) m_dirty |= D_LIGHTS;
	}

	void FFTranslator::LightEnable(uint32_t i, bool on)
	{
		if (i >= 8) return;
		const uint8_t bit = uint8_t(1u << i);
		const uint8_t next = on ? uint8_t(m_lightOn | bit) : uint8_t(m_lightOn & ~bit);
		if (next != m_lightOn) { m_lightOn = next; m_dirty |= D_LIGHTS; }
	}

	void FFTranslator::SetFVF(uint32_t fvf)
	{
		if (fvf == m_fvf) return;
		if (((fvf ^ m_fvf) & FVF_POSITION_MASK) != 0) m_dirty |= D_TRANSFORM;  // RHW ortho on/off
		m_fvf = fvf;
		m_dirty |= D_PIPELINE;
	}

	void FFTranslator::SetViewport(float x, float y, float w, float h, float minZ, float maxZ)
	{
		const Viewport v{ x, y, w, h, minZ, maxZ };
		if (std::memcmp(&v, &m_viewport, sizeof(v)) == 0) return;
		m_viewport = v;
		m_dirty |= D_TARGET | D_TRANSFORM;    // half-pixel offset and RHW ortho depend on it
	}

	void FFTranslator::SetTargetFormats(Format color, Format depth, bool hasDepth, bool hasColorAlpha)
	{
		if (color == m_colorFormat && depth == m_depthFormat && hasDepth == m_hasDepth && hasColorAlpha == m_hasColorAlpha) return;
		m_colorFormat = color; m_depthFormat = depth; m_hasDepth = hasDepth; m_hasColorAlpha = hasColorAlpha;
		m_dirty |= D_PIPELINE;
	}

	uint32_t FFTranslator::VertexCount(uint32_t pt, uint32_t n)
	{
		switch (pt)
		{
		case PT_POINTLIST: return n;
		case PT_LINELIST: return n * 2;
		case PT_LINESTRIP: return n + 1;
		case PT_TRIANGLELIST: return n * 3;
		case PT_TRIANGLESTRIP: case PT_TRIANGLEFAN: return n + 2;
		default: return 0;
		}
	}

	const PipelineKey& FFTranslator::Key(uint32_t pt)
	{
		if (!(m_dirty & D_PIPELINE) && pt == m_keyPrimType) return m_key;
		m_keyPrimType = pt;
		PipelineKey k{};
		k.layout = LayoutFromFVF(m_fvf);
		if (k.layout == kLayoutInvalid) { ++m_stats.unsupportedFVF; k.layout = 0; }

		uint8_t stages = 0;
		while (stages < kMaxStages && m_tss[stages][TSS_COLOROP] != TOP_DISABLE) ++stages;
		k.stages = std::max<uint8_t>(stages, 1);

		switch (pt)
		{
		case PT_POINTLIST: k.topology = uint8_t(PrimitiveTopology::PointList); break;
		case PT_LINELIST: k.topology = uint8_t(PrimitiveTopology::LineList); break;
		case PT_LINESTRIP: k.topology = uint8_t(PrimitiveTopology::LineStrip); break;
		case PT_TRIANGLESTRIP: k.topology = uint8_t(PrimitiveTopology::TriangleStrip); break;
		case PT_TRIANGLEFAN: ++m_stats.triangleFans; [[fallthrough]];   // the sink rewrites fans as lists
		default: k.topology = uint8_t(PrimitiveTopology::TriangleList); break;
		}
		k.fill = m_rs[RS_FILLMODE] == FILL_WIREFRAME ? uint8_t(FillMode::Wireframe) : uint8_t(FillMode::Solid);

		k.blendEnable = m_rs[RS_ALPHABLENDENABLE] ? 1 : 0;
		if (k.blendEnable)
		{
			auto resolveBlend = [&](uint32_t d3dBlend) -> uint8_t {
				Blend b = ToBlend(d3dBlend);
				if (!m_hasColorAlpha)
				{
					// D3D9 X8R8G8B8 targets have no alpha channel: DESTALPHA reads as 1, INVDESTALPHA as 0.
					if (b == Blend::DestAlpha) b = Blend::One;
					else if (b == Blend::InvDestAlpha) b = Blend::Zero;
				}
				return uint8_t(b);
			};
			k.srcBlend = resolveBlend(m_rs[RS_SRCBLEND]);
			k.dstBlend = resolveBlend(m_rs[RS_DESTBLEND]);
			if (m_rs[RS_SRCBLEND] == BLEND_BOTHSRCALPHA) k.dstBlend = uint8_t(Blend::InvSrcAlpha);
			if (m_rs[RS_SRCBLEND] == BLEND_BOTHINVSRCALPHA) k.dstBlend = uint8_t(Blend::SrcAlpha);
			k.blendOp = uint8_t(ToBlendOp(m_rs[RS_BLENDOP]));
			if (m_rs[RS_SEPARATEALPHABLENDENABLE])
			{
				k.srcBlendAlpha = resolveBlend(m_rs[RS_SRCBLENDALPHA]);
				k.dstBlendAlpha = resolveBlend(m_rs[RS_DESTBLENDALPHA]);
				k.blendOpAlpha = uint8_t(ToBlendOp(m_rs[RS_BLENDOPALPHA]));
			}
			else { k.srcBlendAlpha = k.srcBlend; k.dstBlendAlpha = k.dstBlend; k.blendOpAlpha = k.blendOp; }
		}
		else
		{
			k.srcBlend = k.srcBlendAlpha = uint8_t(Blend::One);
			k.dstBlend = k.dstBlendAlpha = uint8_t(Blend::Zero);
		}
		k.writeMask = uint8_t(m_rs[RS_COLORWRITEENABLE] & 0xF);

		k.hasDepth = m_hasDepth ? 1 : 0;
		k.depthTest = (m_hasDepth && m_rs[RS_ZENABLE]) ? 1 : 0;
		k.depthWrite = (k.depthTest && m_rs[RS_ZWRITEENABLE]) ? 1 : 0;
		k.depthFunc = k.depthTest ? uint8_t(ToCompare(m_rs[RS_ZFUNC])) : uint8_t(CompareFunc::Always);
		k.stencil = (m_hasDepth && m_rs[RS_STENCILENABLE]) ? 1 : 0;
		if (k.stencil)
		{
			k.stencilFunc = uint8_t(ToCompare(m_rs[RS_STENCILFUNC]));
			k.stencilFail = uint8_t(ToStencilOp(m_rs[RS_STENCILFAIL]));
			k.stencilDepthFail = uint8_t(ToStencilOp(m_rs[RS_STENCILZFAIL]));
			k.stencilPass = uint8_t(ToStencilOp(m_rs[RS_STENCILPASS]));
			k.stencilRead = uint8_t(m_rs[RS_STENCILMASK]);
			k.stencilWrite = uint8_t(m_rs[RS_STENCILWRITEMASK]);
		}

		// D3D9 culls by screen winding with clockwise front faces: CCW culls
		// counter-clockwise (= back) faces, CW culls the clockwise (= front) ones.
		const uint32_t cull = m_rs[RS_CULLMODE];
		k.cull = uint8_t(cull == CULL_CCW ? CullMode::Back : cull == CULL_CW ? CullMode::Front : CullMode::None);
		k.scissor = m_rs[RS_SCISSORTESTENABLE] ? 1 : 0;
		k.colorFormat = uint8_t(m_colorFormat);
		k.depthFormat = uint8_t(m_hasDepth ? m_depthFormat : Format::Unknown);
		// D3D9 supplies a normalized depth offset as float bits; the RHI uses depth units.
		k.depthBias = int32_t(std::lround(AsFloat(m_rs[RS_DEPTHBIAS]) * 16777216.0f));
		k.slopeScaledDepthBias = AsFloat(m_rs[RS_SLOPESCALEDEPTHBIAS]);

		m_key = k;
		m_dirty &= ~D_PIPELINE;
		return m_key;
	}

	SamplerKey FFTranslator::Sampler(uint32_t stage) const
	{
		SamplerKey k{};
		if (stage >= 8) return k;
		const uint32_t* s = m_samp[stage];
		const bool aniso = s[SAMP_MINFILTER] == TEXF_ANISOTROPIC || s[SAMP_MAGFILTER] == TEXF_ANISOTROPIC;
		k.minFilter = uint8_t(ToFilter(s[SAMP_MINFILTER]));
		k.magFilter = uint8_t(ToFilter(s[SAMP_MAGFILTER]));
		k.mipFilter = uint8_t(s[SAMP_MIPFILTER] == TEXF_NONE ? Filter::Point : ToFilter(s[SAMP_MIPFILTER]));
		if (k.mipFilter == uint8_t(Filter::Anisotropic)) k.mipFilter = uint8_t(Filter::Linear);
		k.noMips = s[SAMP_MIPFILTER] == TEXF_NONE ? 1 : 0;
		k.u = uint8_t(ToAddress(s[SAMP_ADDRESSU]));
		k.v = uint8_t(ToAddress(s[SAMP_ADDRESSV]));
		k.w = uint8_t(ToAddress(s[SAMP_ADDRESSW]));
		k.maxAnisotropy = aniso ? uint8_t(std::clamp<uint32_t>(s[SAMP_MAXANISOTROPY], 1, 16)) : 1;
		k.mipLodBias = AsFloat(s[SAMP_MIPMAPLODBIAS]);
		k.border = (k.u == uint8_t(AddressMode::Border) || k.v == uint8_t(AddressMode::Border)) ? s[SAMP_BORDERCOLOR] : 0;
		return k;
	}

	void FFTranslator::SetMatrix(Float4x4& dst, const float* m)
	{
		for (int i = 0; i < 4; ++i)
			for (int j = 0; j < 4; ++j)
				dst.m[i * 4 + j] = m[j * 4 + i];
	}

	void FFTranslator::BuildTransforms()
	{
		FFTransformsCB& t = m_transforms;
		const bool rhw = (m_fvf & FVF_POSITION_MASK) == FVF_XYZRHW;
		const float w = m_viewport.width > 0 ? m_viewport.width : 1.0f;
		const float h = m_viewport.height > 0 ? m_viewport.height : 1.0f;
		if (rhw)
		{
			// pretransformed: render-target pixels -> clip space of the current viewport
			const float ortho[16] = {
				2.0f / w, 0, 0, 0,
				0, -2.0f / h, 0, 0,
				0, 0, 1, 0,
				-1.0f - 2.0f * m_viewport.x / w, 1.0f + 2.0f * m_viewport.y / h, 0, 1 };
			float I[16]; Identity(I);
			SetMatrix(t.world, I); SetMatrix(t.worldView, I); SetMatrix(t.worldViewProj, ortho);
		}
		else
		{
			float wv[16], wvp[16];
			Mul(m_world, m_view, wv);
			Mul(wv, m_proj, wvp);
			SetMatrix(t.world, m_world); SetMatrix(t.worldView, wv); SetMatrix(t.worldViewProj, wvp);
		}
		for (uint32_t s = 0; s < kMaxStages; ++s)
		{
			const float* m = m_tex[s];
			t.texMat[s * 2 + 0] = { m[0], m[4], m[8], m[12] };
			t.texMat[s * 2 + 1] = { m[1], m[5], m[9], m[13] };
		}
		// D3D9 samples pixel centers at integer coordinates, D3D10+ and the
		// other APIs at +0.5: move everything half a pixel right/down.
		t.halfPixel = { 1.0f / w, -1.0f / h, 0, 0 };
	}

	void FFTranslator::BuildState()
	{
		FFStateCB& c = m_state;
		c.matDiffuse = Color(m_material.diffuse);
		c.matAmbient = Color(m_material.ambient);
		c.matSpecular = Color(m_material.specular); c.matSpecular.w = m_material.power;
		c.matEmissive = Color(m_material.emissive);
		c.globalAmbient = Color(m_rs[RS_AMBIENT]);
		c.tfactor = Color(m_rs[RS_TEXTUREFACTOR]);
		c.fogColor = Color(m_rs[RS_FOGCOLOR]);
		const float fs = AsFloat(m_rs[RS_FOGSTART]), fe = AsFloat(m_rs[RS_FOGEND]);
		c.fogParams = { fs, fe, AsFloat(m_rs[RS_FOGDENSITY]), std::fabs(fe - fs) > 1e-6f ? 1.0f / (fe - fs) : 0.0f };
		c.alphaRef = { float(m_rs[RS_ALPHAREF] & 0xFF) / 255.0f, 0, 0, 0 };
		const uint32_t fogMode = m_rs[RS_FOGTABLEMODE] != FOG_NONE ? m_rs[RS_FOGTABLEMODE] : m_rs[RS_FOGVERTEXMODE];
		c.fogMode = { int32_t(fogMode), m_rs[RS_RANGEFOGENABLE] ? 1 : 0, m_rs[RS_FOGENABLE] ? 1 : 0, 0 };
		c.matSource = { int32_t(m_rs[RS_DIFFUSEMATERIALSOURCE]), int32_t(m_rs[RS_AMBIENTMATERIALSOURCE]),
			int32_t(m_rs[RS_SPECULARMATERIALSOURCE]), int32_t(m_rs[RS_EMISSIVEMATERIALSOURCE]) };
		c.alphaTest = { m_rs[RS_ALPHATESTENABLE] ? 1 : 0, int32_t(m_rs[RS_ALPHAFUNC]), m_rs[RS_NORMALIZENORMALS] ? 1 : 0, m_rs[RS_COLORVERTEX] ? 1 : 0 };

		auto op = [this](uint32_t o) -> int32_t
		{
			switch (o)
			{
			case TOP_DISABLE: return FF_OP_DISABLE;
			case TOP_SELECTARG1: return FF_OP_SELECTARG1;
			case TOP_SELECTARG2: return FF_OP_SELECTARG2;
			case TOP_MODULATE: return FF_OP_MODULATE;
			case TOP_ADD: return FF_OP_ADD;
			case TOP_MODULATEALPHA_ADDCOLOR: return FF_OP_MODULATEALPHA_ADDCOLOR;
			case TOP_MODULATEINVALPHA_ADDCOLOR: return FF_OP_MODULATEINVALPHA_ADDCOLOR;
			case TOP_BLENDDIFFUSEALPHA: return FF_OP_BLENDDIFFUSEALPHA;
			default: ++m_stats.unsupportedTexOp; return FF_OP_MODULATE;
			}
		};
		auto arg = [](uint32_t a) -> int32_t
		{
			switch (a & TA_SELECTMASK)
			{
			case TA_DIFFUSE: return FF_ARG_DIFFUSE;
			case TA_TEXTURE: return FF_ARG_TEXTURE;
			case TA_TFACTOR: return FF_ARG_TFACTOR;
			default: return FF_ARG_CURRENT;
			}
		};
		for (uint32_t s = 0; s < kMaxStages; ++s)
		{
			const uint32_t* t = m_tss[s];
			c.stageColor[s] = { op(t[TSS_COLOROP]), arg(t[TSS_COLORARG1]), arg(t[TSS_COLORARG2]), 0 };
			c.stageAlpha[s] = { op(t[TSS_ALPHAOP]), arg(t[TSS_ALPHAARG1]), arg(t[TSS_ALPHAARG2]), 0 };
			const uint32_t tci = t[TSS_TEXCOORDINDEX];
			int32_t src = (tci & 0xFFFF) ? FF_TCI_SET1 : FF_TCI_SET0;
			if ((tci & 0xFFFF0000) == TSS_TCI_CAMERASPACEPOSITION || (tci & 0xFFFF0000) == TSS_TCI_CAMERASPACENORMAL) src = FF_TCI_CAMERAPOS;
			else if ((tci & 0xFFFF0000) == TSS_TCI_CAMERASPACEREFLECTIONVECTOR) src = FF_TCI_REFLECTION;
			c.stageTex[s] = { src, (t[TSS_TEXTURETRANSFORMFLAGS] & 0xFF) != 0 ? 1 : 0, 0, 0 };
		}

		// active lights, compacted, in camera space
		int32_t n = 0;
		for (uint32_t i = 0; i < 8 && n < int32_t(kMaxLights); ++i)
		{
			if (!(m_lightOn & (1u << i))) continue;
			const Light& l = m_lights[i];
			FFLightCB& L = c.lights[n++];
			L.diffuse = Color(l.diffuse); L.specular = Color(l.specular); L.ambient = Color(l.ambient);
			const float* v = m_view;
			const float px = l.position.x, py = l.position.y, pz = l.position.z;
			L.positionVS = { px * v[0] + py * v[4] + pz * v[8] + v[12], px * v[1] + py * v[5] + pz * v[9] + v[13],
				px * v[2] + py * v[6] + pz * v[10] + v[14], l.range };
			const float dx = l.direction.x, dy = l.direction.y, dz = l.direction.z;
			float d[3] = { dx * v[0] + dy * v[4] + dz * v[8], dx * v[1] + dy * v[5] + dz * v[9], dx * v[2] + dy * v[6] + dz * v[10] };
			const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
			if (len > 1e-12f) { d[0] /= len; d[1] /= len; d[2] /= len; }
			L.directionVS = { d[0], d[1], d[2], l.falloff };
			L.attenuation = { l.attenuation0, l.attenuation1, l.attenuation2, 0 };
			L.spot = { std::cos(l.theta * 0.5f), std::cos(l.phi * 0.5f), 0, 0 };
			L.type = { int32_t(l.type), 0, 0, 0 };
		}
		c.lightCtl = { m_rs[RS_LIGHTING] ? 1 : 0, n, m_rs[RS_SPECULARENABLE] ? 1 : 0, m_rs[RS_LOCALVIEWER] ? 1 : 0 };
	}

	const FFTransformsCB& FFTranslator::Transforms()
	{
		if (m_dirty & D_TRANSFORM) { BuildTransforms(); m_dirty &= ~D_TRANSFORM; }
		return m_transforms;
	}

	const FFStateCB& FFTranslator::State()
	{
		if (m_dirty & (D_FFSTATE | D_LIGHTS)) { BuildState(); m_dirty &= ~(D_FFSTATE | D_LIGHTS); }
		return m_state;
	}
}
