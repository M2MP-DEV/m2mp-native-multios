// SPDX-License-Identifier: MIT
// GLES3Device.cpp - OpenGL ES 3.0 / WebGL2 backend of the RHI, see GLES3Device.h.
#include "GLES3Device.h"
#include "GLES3Api.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <unordered_map>
#include <vector>

namespace rhi::gles3
{
	namespace
	{
		constexpr uint32_t kUniformSlots = 3;      // Object, Material, Frame
		constexpr uint32_t kTextureSlots = 4;
		constexpr uint32_t kUploadUnit = kTextureSlots; // texture unit used for uploads, never sampled
		constexpr uint32_t kMaxAttribs = 8;
		constexpr uint32_t kUniformRingSize = 1u << 20;

		uint32_t UniformSlot(BindGroup g)
		{
			switch (g)
			{
			case BindGroup::Object: return 0;   // FFTransforms
			case BindGroup::Material: return 1; // FFState
			default: return 2;                  // FFShadow
			}
		}

		// ---------------------------------------------------------- formats

		enum class Convert : uint8_t { None, SwapRB, Rot1, Rot4, DecodeBC };

		struct GLFormat
		{
			GLenum internal = 0, format = 0, type = 0;
			uint32_t bytes = 0;        // per texel, per 4x4 block when compressed
			bool compressed = false;
			Convert convert = Convert::None;
		};

		bool IsBC(Format f) { return f == Format::BC1_UNorm || f == Format::BC2_UNorm || f == Format::BC3_UNorm; }

		GLFormat ToGL(Format f, bool s3tc)
		{
			switch (f)
			{
			case Format::RGBA8_UNorm: return { GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4 };
			case Format::RGBA8_UNorm_sRGB: return { GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, 4 };
			case Format::BGRA8_UNorm: return { GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4, false, Convert::SwapRB };
			case Format::BGRA8_UNorm_sRGB: return { GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, 4, false, Convert::SwapRB };
			// Direct3D packs these with blue in the low bits like GL's 5_6_5; the alpha formats
			// keep alpha in the top bits, GL in the low bits: rotated on upload.
			case Format::B5G6R5_UNorm: return { GL_RGB565, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, 2 };
			case Format::B5G5R5A1_UNorm: return { GL_RGB5_A1, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, 2, false, Convert::Rot1 };
			case Format::B4G4R4A4_UNorm: return { GL_RGBA4, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, 2, false, Convert::Rot4 };
			case Format::RGB10A2_UNorm: return { GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, 4 };
			case Format::RGBA16_Float: return { GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, 8 };
			case Format::R8_UNorm: return { GL_R8, GL_RED, GL_UNSIGNED_BYTE, 1 };
			case Format::R16_Float: return { GL_R16F, GL_RED, GL_HALF_FLOAT, 2 };
			case Format::R32_Float: return { GL_R32F, GL_RED, GL_FLOAT, 4 };
			case Format::BC1_UNorm:
			case Format::BC2_UNorm:
			case Format::BC3_UNorm:
			{
				if (!s3tc) return { GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4, false, Convert::DecodeBC };
				const GLenum e = f == Format::BC1_UNorm ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
					: f == Format::BC2_UNorm ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
				return { e, 0, 0, f == Format::BC1_UNorm ? 8u : 16u, true };
			}
			case Format::D16_UNorm: return { GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, 2 };
			case Format::D24_UNorm_S8_UInt: return { GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, 4 };
			case Format::D32_Float: return { GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, 4 };
			default: return {};
			}
		}

		// ---------------------------------------------------------- BC decoding (no S3TC in the driver)

		void Expand565(uint16_t c, uint8_t* o)
		{
			const uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
			o[0] = uint8_t(r << 3 | r >> 2); o[1] = uint8_t(g << 2 | g >> 4); o[2] = uint8_t(b << 3 | b >> 2); o[3] = 255;
		}

		void DecodeColorBlock(const uint8_t* s, bool threeColor, uint8_t px[16][4])
		{
			const uint16_t c0 = uint16_t(s[0] | s[1] << 8), c1 = uint16_t(s[2] | s[3] << 8);
			uint8_t pal[4][4];
			Expand565(c0, pal[0]); Expand565(c1, pal[1]);
			if (!threeColor || c0 > c1)
				for (int k = 0; k < 3; ++k)
				{
					pal[2][k] = uint8_t((2 * pal[0][k] + pal[1][k] + 1) / 3);
					pal[3][k] = uint8_t((pal[0][k] + 2 * pal[1][k] + 1) / 3);
				}
			else
				for (int k = 0; k < 3; ++k) { pal[2][k] = uint8_t((pal[0][k] + pal[1][k]) / 2); pal[3][k] = 0; }
			pal[2][3] = 255;
			pal[3][3] = (!threeColor || c0 > c1) ? 255 : 0;
			const uint32_t idx = uint32_t(s[4]) | uint32_t(s[5]) << 8 | uint32_t(s[6]) << 16 | uint32_t(s[7]) << 24;
			for (int i = 0; i < 16; ++i) std::memcpy(px[i], pal[(idx >> (2 * i)) & 3], 4);
		}

		// BC1/2/3 to tightly packed RGBA8. pitch = bytes per row of blocks.
		void DecodeBC(Format f, const uint8_t* src, uint32_t pitch, uint32_t w, uint32_t h, std::vector<uint8_t>& out)
		{
			out.assign(size_t(w) * h * 4, 0);
			const uint32_t blockBytes = f == Format::BC1_UNorm ? 8 : 16;
			for (uint32_t by = 0; by < (h + 3) / 4; ++by)
				for (uint32_t bx = 0; bx < (w + 3) / 4; ++bx)
				{
					const uint8_t* b = src + size_t(by) * pitch + size_t(bx) * blockBytes;
					uint8_t px[16][4];
					if (f == Format::BC1_UNorm) DecodeColorBlock(b, true, px);
					else
					{
						DecodeColorBlock(b + 8, false, px);
						if (f == Format::BC2_UNorm)
							for (int i = 0; i < 16; ++i) px[i][3] = uint8_t(((b[i / 2] >> (4 * (i & 1))) & 15) * 17);
						else
						{
							uint8_t a[8] = { b[0], b[1] };
							if (a[0] > a[1]) for (int k = 1; k < 7; ++k) a[k + 1] = uint8_t(((7 - k) * a[0] + k * a[1] + 3) / 7);
							else { for (int k = 1; k < 5; ++k) a[k + 1] = uint8_t(((5 - k) * a[0] + k * a[1] + 2) / 5); a[6] = 0; a[7] = 255; }
							uint64_t bits = 0;
							for (int k = 0; k < 6; ++k) bits |= uint64_t(b[2 + k]) << (8 * k);
							for (int i = 0; i < 16; ++i) px[i][3] = a[(bits >> (3 * i)) & 7];
						}
					}
					for (uint32_t y = 0; y < 4; ++y)
						for (uint32_t x = 0; x < 4; ++x)
						{
							const uint32_t X = bx * 4 + x, Y = by * 4 + y;
							if (X < w && Y < h) std::memcpy(&out[(size_t(Y) * w + X) * 4], px[y * 4 + x], 4);
						}
				}
		}

		// ---------------------------------------------------------- state tables

		GLenum ToGL(Blend b)
		{
			static const GLenum t[] = { GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
				GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR };
			return t[size_t(b) < std::size(t) ? size_t(b) : 1];
		}
		GLenum ToGL(BlendOp o)
		{
			static const GLenum t[] = { GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX };
			return t[size_t(o) < std::size(t) ? size_t(o) : 0];
		}
		GLenum ToGL(CompareFunc c) { return GLenum(GL_NEVER + uint32_t(c)); } // same order as GL_NEVER..GL_ALWAYS
		GLenum ToGL(StencilOp s)
		{
			static const GLenum t[] = { GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP };
			return t[size_t(s) < std::size(t) ? size_t(s) : 0];
		}
		GLenum ToGL(PrimitiveTopology t)
		{
			switch (t)
			{
			case PrimitiveTopology::PointList: return GL_POINTS;
			case PrimitiveTopology::LineList: return GL_LINES;
			case PrimitiveTopology::LineStrip: return GL_LINE_STRIP;
			case PrimitiveTopology::TriangleStrip: return GL_TRIANGLE_STRIP;
			default: return GL_TRIANGLES;
			}
		}
		GLenum ToGL(AddressMode m)
		{
			switch (m)
			{
			case AddressMode::Mirror: return GL_MIRRORED_REPEAT;
			case AddressMode::Clamp: case AddressMode::Border: return GL_CLAMP_TO_EDGE;
			default: return GL_REPEAT;
			}
		}

		struct AttribFormat { GLint size; GLenum type; GLboolean normalized; };
		AttribFormat ToGL(VertexFormat f)
		{
			switch (f)
			{
			case VertexFormat::Float2: return { 2, GL_FLOAT, GL_FALSE };
			case VertexFormat::Float3: return { 3, GL_FLOAT, GL_FALSE };
			case VertexFormat::Float4: return { 4, GL_FLOAT, GL_FALSE };
			case VertexFormat::UByte4: return { 4, GL_UNSIGNED_BYTE, GL_FALSE };
			default: return { 4, GL_UNSIGNED_BYTE, GL_TRUE }; // UByte4_UNorm, Color_BGRA8 (shader swizzles)
			}
		}

		// same locations as the SDL3 GPU backend (ff_common.hlsli)
		uint32_t Location(VertexSemantic s)
		{
			switch (s)
			{
			case VertexSemantic::Normal: return 1;
			case VertexSemantic::Color0: return 2;
			case VertexSemantic::Color1: return 3;
			case VertexSemantic::TexCoord0: return 4;
			case VertexSemantic::TexCoord1: return 5;
			case VertexSemantic::BlendWeight: return 6;
			case VertexSemantic::BlendIndices: return 7;
			default: return 0;
			}
		}

		uint64_t BlendKey(const BlendState& b)
		{
			return uint64_t(b.enable) | uint64_t(b.src) << 1 | uint64_t(b.dst) << 5 | uint64_t(b.op) << 9 | uint64_t(b.srcAlpha) << 12 |
				uint64_t(b.dstAlpha) << 16 | uint64_t(b.opAlpha) << 20 | uint64_t(b.writeMask & 0xF) << 23;
		}
		uint64_t DepthKey(const DepthStencilState& d, bool hasDepth)
		{
			return uint64_t(hasDepth && d.depthTest) | uint64_t(hasDepth && d.depthWrite) << 1 | uint64_t(d.depthFunc) << 2 |
				uint64_t(hasDepth && d.stencil) << 5 | uint64_t(d.stencilRead) << 6 | uint64_t(d.stencilWrite) << 14 |
				uint64_t(d.stencilFunc) << 22 | uint64_t(d.stencilFail) << 25 | uint64_t(d.stencilDepthFail) << 28 | uint64_t(d.stencilPass) << 31;
		}

		// ---------------------------------------------------------- objects

		class GLES3Device;

		class GLBuffer final : public Buffer
		{
		public:
			GLES3Device* dev = nullptr;
			BufferDesc desc;
			GLuint id = 0;
			GLenum target = GL_ARRAY_BUFFER;
			std::vector<uint8_t> cpu;          // uniform buffers live on the CPU only
			uint64_t version = 1;              // bumped by every CPU write
			uint64_t orphanedInFrame = 0;
			~GLBuffer() override;
			const BufferDesc& Desc() const override { return desc; }
		};

		class GLTexture final : public Texture
		{
		public:
			GLES3Device* dev = nullptr;
			TextureDesc desc;
			GLuint id = 0;      // texture
			GLuint rb = 0;      // multisample renderbuffer instead of a texture
			GLenum target = GL_TEXTURE_2D;
			GLFormat gf;
			~GLTexture() override { Release(); }
			void Release();
			const TextureDesc& Desc() const override { return desc; }
		};

		class GLSampler final : public Sampler
		{
		public:
			GLuint id = 0;
			~GLSampler() override { if (id) gl::DeleteSamplers(1, &id); }
		};

		class GLPipeline final : public Pipeline
		{
		public:
			GLES3Device* dev = nullptr;
			GLuint program = 0;
			bool ownsProgram = false;
			std::array<VertexAttribute, kMaxAttribs> attrs{};
			uint32_t numAttrs = 0;
			std::array<uint16_t, 4> strides{};
			GLenum mode = GL_TRIANGLES;
			BlendState blend; DepthStencilState depth; RasterState raster;
			bool hasDepth = false;
			uint64_t blendKey = 0, depthKey = 0;
			uint32_t samplers = 0;
			uint64_t hash = 0;
			~GLPipeline() override;
			uint64_t Hash() const override { return hash; }
		};

		class GLSwapchain final : public Swapchain
		{
		public:
			GLES3Device* dev = nullptr;
			SDL_Window* window = nullptr;
			SwapchainDesc desc;
			GLTexture back;                    // the frame is drawn here and copied into the window
			bool presentedLast = false;
			~GLSwapchain() override;
			bool Resize(uint32_t w, uint32_t h) override { desc.width = w; desc.height = h; return true; }
			bool Present() override { return presentedLast; } // EndFrame presents
			void SetVsync(bool on) override { desc.vsync = on; SDL_GL_SetSwapInterval(on ? 1 : 0); }
			Texture* BackBuffer() override { return &back; }
			Format BackBufferFormat() const override { return Format::RGBA8_UNorm; }
			ColorSpace ActiveColorSpace() const override { return ColorSpace::SRGB; }
			DisplayHdrInfo HdrInfo() const override { return {}; }
			uint32_t Width() const override { int w = 0, h = 0; SDL_GetWindowSizeInPixels(window, &w, &h); return uint32_t(w); }
			uint32_t Height() const override { int w = 0, h = 0; SDL_GetWindowSizeInPixels(window, &w, &h); return uint32_t(h); }
		};

		// ---------------------------------------------------------- command list (immediate)

		struct UniformBinding { GLBuffer* buffer = nullptr; uint32_t offset = 0, size = 0; uint64_t version = 0; };

		class GLCommandList final : public CommandList
		{
		public:
			GLES3Device* dev = nullptr;

			void BeginRenderPass(const RenderPassDesc& pass) override;
			void EndRenderPass() override;
			void SetPipeline(Pipeline* p) override { pipe = static_cast<GLPipeline*>(p); }
			void SetViewport(const Viewport& v) override
			{
				gl::Viewport(GLint(v.x), GLint(v.y), GLsizei(v.width), GLsizei(v.height));
				gl::DepthRangef(v.minDepth, v.maxDepth);
				viewport = { int32_t(v.x), int32_t(v.y), int32_t(v.x + v.width), int32_t(v.y + v.height) };
			}
			void SetScissor(const Rect& r) override { scissor = r; haveScissor = true; }
			void SetBlendFactor(const Color& k) override { gl::BlendColor(k.r, k.g, k.b, k.a); }
			void SetStencilRef(uint8_t ref) override { if (ref != stencilRef) { stencilRef = ref; appliedDepth = ~0ull; } }
			void SetVertexBuffer(uint32_t slot, Buffer* b, uint32_t offset) override
			{
				if (slot >= 4) return;
				vb[slot] = static_cast<GLBuffer*>(b); vbOffset[slot] = offset; attribsDirty = true;
			}
			void SetIndexBuffer(Buffer* b, IndexType t, uint32_t offset) override
			{
				ib = static_cast<GLBuffer*>(b); ibType = t; ibOffset = offset;
			}
			void SetUniforms(BindGroup g, Buffer* b, uint32_t offset, uint32_t size) override;
			void SetTexture(BindGroup, uint32_t slot, Texture* t) override { if (slot < kTextureSlots) tex[slot] = static_cast<GLTexture*>(t); }
			void SetSampler(BindGroup, uint32_t slot, Sampler* s) override { if (slot < kTextureSlots) smp[slot] = static_cast<GLSampler*>(s); }
			uint32_t UploadDynamic(Buffer* ring, const void* data, uint32_t size) override;
			void UpdateBuffer(Buffer* b, const void* data, uint32_t size, uint32_t offset) override;
			void UpdateTexture(Texture* t, uint32_t mip, uint32_t layer, const SubresourceData& d, const Rect* r) override;
			void Draw(uint32_t vc, uint32_t fv, uint32_t ic, uint32_t fi) override;
			void DrawIndexed(uint32_t ic, uint32_t fi, int32_t bv, uint32_t inst, uint32_t finst) override;

			bool Prepare(int32_t baseVertex);
			void ApplyState();
			void InvalidateState()
			{
				appliedPipe = nullptr; appliedBlend = appliedDepth = ~0ull; appliedRaster = ~0ull; attribsDirty = true;
				appliedScissor = -1; boundIB = 0;
				for (auto& u : uploaded) u = {};
				for (uint32_t i = 0; i < kTextureSlots; ++i) { boundTex[i] = 0; boundSmp[i] = ~0u; }
			}

			bool inPass = false;
			RenderPassDesc pass{};
			std::array<GLTexture*, 4> passColor{};
			uint32_t passColorCount = 0;
			GLTexture* passDepth = nullptr;
			GLuint passFbo = 0;

			GLPipeline* pipe = nullptr;
			GLPipeline* appliedPipe = nullptr;
			GLuint currentProgram = 0;
			uint64_t appliedBlend = ~0ull, appliedDepth = ~0ull, appliedRaster = ~0ull;
			Rect viewport{}, scissor{};
			bool haveScissor = false;
			int appliedScissor = -1;          // -1 unknown, 0 off, 1 on
			Rect appliedScissorRect{};
			uint8_t stencilRef = 0;
			GLBuffer* vb[4]{}; uint32_t vbOffset[4]{};
			bool attribsDirty = true;
			int32_t attribsBase = 0;
			uint32_t enabledAttribs = 0;
			GLBuffer* ib = nullptr; IndexType ibType = IndexType::UInt16; uint32_t ibOffset = 0;
			GLuint boundIB = 0;
			UniformBinding uniforms[kUniformSlots]{}, uploaded[kUniformSlots]{};
			GLTexture* tex[kTextureSlots]{};
			GLSampler* smp[kTextureSlots]{};
			GLuint boundTex[kTextureSlots]{};
			GLuint boundSmp[kTextureSlots]{};
			std::unordered_map<Buffer*, uint32_t> ringOffset;
		};

		// ---------------------------------------------------------- shader pack

		struct PackEntry { uint32_t key; uint8_t stage, format, samplers, ubos; char entry[16]; uint32_t offset, size; };

		// ---------------------------------------------------------- device

		class GLES3Device final : public Device
		{
		public:
			SDL_Window* window = nullptr;     // the window the context was created on
			bool ownsWindow = false;
			SDL_GLContext context = nullptr;
			DeviceCaps caps;
			std::string lastError;
			GLCommandList cmd;
			GLSwapchain* swap = nullptr;
			uint64_t frameSerial = 1;
			std::vector<uint8_t> pack;
			std::vector<PackEntry> packEntries;
			std::unordered_map<uint64_t, GLuint> programs;          // (vertex key << 32) | pixel key
			std::map<std::array<const GLTexture*, 5>, GLuint> framebuffers;
			GLuint vao = 0;
			GLuint uniformRing = 0;
			uint32_t uniformAt = 0, uniformAlign = 256;
			GLint maxSamples = 1;
			float maxAnisotropy = 1.0f;
			bool anisotropy = false;
			GLTexture white;
			GLSampler defaultSampler;

			~GLES3Device() override
			{
				if (!context) return;
				SDL_GL_MakeCurrent(window, context);
				for (auto& f : framebuffers) gl::DeleteFramebuffers(1, &f.second);
				framebuffers.clear();
				for (auto& p : programs) gl::DeleteProgram(p.second);
				white.Release();
				if (defaultSampler.id) { gl::DeleteSamplers(1, &defaultSampler.id); defaultSampler.id = 0; }
				if (uniformRing) gl::DeleteBuffers(1, &uniformRing);
				if (vao) gl::DeleteVertexArrays(1, &vao);
				SDL_GL_DestroyContext(context);
				if (ownsWindow && window) SDL_DestroyWindow(window);
			}

			const DeviceCaps& Caps() const override { return caps; }
			Backend GetBackend() const override { return Backend::GLES3; }
			const std::string& LastError() const override { return lastError; }

			bool SupportsSampleCount(Format format, uint8_t samples) const override
			{
				if (samples == 1) return true;
				if (samples != 2 && samples != 4 && samples != 8) return false;
				if (IsBC(format) || ToGL(format, false).internal == 0) return false;
				return samples <= maxSamples;
			}

			bool HasShaderVariant(uint8_t stage, uint32_t key) const override
			{
				for (const PackEntry& e : packEntries)
					if (e.stage == stage && e.key == key) return true;
				return false;
			}

			bool Fail(const std::string& what) { lastError = what; return false; }

			bool LoadPack(const char* folder)
			{
				const std::string path = std::string(folder ? folder : ".") + "/ff_uber.glsl.pack";
				std::ifstream f(path, std::ios::binary);
				if (!f) return Fail("shader pack not found: " + path);
				pack.assign(std::istreambuf_iterator<char>(f), {});
				if (pack.size() < 12 || std::memcmp(pack.data(), "M2SH", 4) != 0) return Fail("bad shader pack: " + path);
				uint32_t version, count;
				std::memcpy(&version, pack.data() + 4, 4); std::memcpy(&count, pack.data() + 8, 4);
				if (version != 1 || pack.size() < 12 + size_t(count) * 32) return Fail("shader pack version: " + path);
				packEntries.resize(count);
				for (uint32_t i = 0; i < count; ++i)
				{
					const uint8_t* p = pack.data() + 12 + i * 32;
					PackEntry& e = packEntries[i];
					std::memcpy(&e.key, p, 4); e.stage = p[4]; e.format = p[5]; e.samplers = p[6]; e.ubos = p[7];
					std::memcpy(e.entry, p + 8, 16); e.entry[15] = 0;
					std::memcpy(&e.offset, p + 24, 4); std::memcpy(&e.size, p + 28, 4);
					if (size_t(e.offset) + e.size > pack.size()) return Fail("shader pack truncated");
					if (e.format != uint8_t(ShaderFormat::GLSL)) return Fail("shader pack is not GLSL: " + path);
				}
				return true;
			}

			const PackEntry* FindPack(uint8_t stage, uint32_t key)
			{
				for (const PackEntry& e : packEntries)
					if (e.stage == stage && e.key == key) return &e;
				lastError = "shader variant missing in pack: stage " + std::to_string(stage) + " key " + std::to_string(key);
				return nullptr;
			}

			GLuint Compile(GLenum type, const char* src, size_t len)
			{
				const GLuint s = gl::CreateShader(type);
				const GLint n = GLint(len);
				gl::ShaderSource(s, 1, &src, &n);
				gl::CompileShader(s);
				GLint ok = 0;
				gl::GetShaderiv(s, GL_COMPILE_STATUS, &ok);
				if (!ok)
				{
					GLint logLen = 0; gl::GetShaderiv(s, GL_INFO_LOG_LENGTH, &logLen);
					std::string log(size_t(std::max(logLen, 1)), '\0');
					gl::GetShaderInfoLog(s, GLsizei(log.size()), nullptr, log.data());
					lastError = std::string(type == GL_VERTEX_SHADER ? "vertex" : "pixel") + " shader: " + log.c_str();
					gl::DeleteShader(s);
					return 0;
				}
				return s;
			}

			// Links a program and assigns the fixed bindings: uniform blocks FFTransforms 0,
			// FFState 1, FFShadow 2, samplers g_ts<n> to texture unit n.
			GLuint Link(const char* vs, size_t vsLen, const char* ps, size_t psLen)
			{
				const GLuint v = Compile(GL_VERTEX_SHADER, vs, vsLen);
				if (!v) return 0;
				const GLuint f = Compile(GL_FRAGMENT_SHADER, ps, psLen);
				if (!f) { gl::DeleteShader(v); return 0; }
				const GLuint p = gl::CreateProgram();
				gl::AttachShader(p, v); gl::AttachShader(p, f);
				gl::LinkProgram(p);
				gl::DeleteShader(v); gl::DeleteShader(f);
				GLint ok = 0;
				gl::GetProgramiv(p, GL_LINK_STATUS, &ok);
				if (!ok)
				{
					GLint logLen = 0; gl::GetProgramiv(p, GL_INFO_LOG_LENGTH, &logLen);
					std::string log(size_t(std::max(logLen, 1)), '\0');
					gl::GetProgramInfoLog(p, GLsizei(log.size()), nullptr, log.data());
					lastError = std::string("link: ") + log.c_str();
					gl::DeleteProgram(p);
					return 0;
				}
				static const char* const blocks[kUniformSlots] = { "FFTransforms", "FFState", "FFShadow" };
				for (uint32_t i = 0; i < kUniformSlots; ++i)
				{
					const GLuint idx = gl::GetUniformBlockIndex(p, blocks[i]);
					if (idx != GL_INVALID_INDEX) gl::UniformBlockBinding(p, idx, i);
				}
				gl::UseProgram(p);
				for (uint32_t i = 0; i < kTextureSlots; ++i)
				{
					const char name[] = { 'g', '_', 't', 's', char('0' + i), 0 };
					const GLint loc = gl::GetUniformLocation(p, name);
					if (loc >= 0) gl::Uniform1i(loc, GLint(i));
				}
				gl::UseProgram(cmd.currentProgram);
				return p;
			}

			GLuint PackProgram(uint32_t vsKey, uint32_t psKey)
			{
				const uint64_t id = uint64_t(vsKey) << 32 | psKey;
				if (auto it = programs.find(id); it != programs.end()) return it->second;
				const PackEntry* v = FindPack(0, vsKey);
				const PackEntry* f = v ? FindPack(1, psKey) : nullptr;
				if (!f) return 0;
				const GLuint p = Link(reinterpret_cast<const char*>(pack.data() + v->offset), v->size,
					reinterpret_cast<const char*>(pack.data() + f->offset), f->size);
				if (p) programs[id] = p;
				return p;
			}

			// ----- framebuffers (cached per attachment set)
			GLuint Framebuffer(const GLTexture* const* colors, uint32_t n, const GLTexture* depth)
			{
				std::array<const GLTexture*, 5> key{};
				for (uint32_t i = 0; i < n && i < 4; ++i) key[i] = colors[i];
				key[4] = depth;
				if (auto it = framebuffers.find(key); it != framebuffers.end()) return it->second;
				GLuint fbo = 0;
				gl::GenFramebuffers(1, &fbo);
				gl::BindFramebuffer(GL_FRAMEBUFFER, fbo);
				GLenum bufs[4] = { GL_NONE, GL_NONE, GL_NONE, GL_NONE };
				auto attach = [](GLenum point, const GLTexture* t)
				{
					if (t->rb) gl::FramebufferRenderbuffer(GL_FRAMEBUFFER, point, GL_RENDERBUFFER, t->rb);
					else if (t->target == GL_TEXTURE_2D_ARRAY) gl::FramebufferTextureLayer(GL_FRAMEBUFFER, point, t->id, 0, 0);
					else gl::FramebufferTexture2D(GL_FRAMEBUFFER, point, t->target == GL_TEXTURE_CUBE_MAP ? GL_TEXTURE_CUBE_MAP_POSITIVE_X : GL_TEXTURE_2D, t->id, 0);
				};
				for (uint32_t i = 0; i < n && i < 4; ++i)
					if (colors[i]) { attach(GL_COLOR_ATTACHMENT0 + i, colors[i]); bufs[i] = GL_COLOR_ATTACHMENT0 + i; }
				if (depth)
					attach(depth->desc.format == Format::D24_UNorm_S8_UInt ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT, depth);
				gl::DrawBuffers(GLsizei(std::max(n, 1u)), bufs);
				const GLenum status = gl::CheckFramebufferStatus(GL_FRAMEBUFFER);
				if (status != GL_FRAMEBUFFER_COMPLETE)
				{
					char b[64]; std::snprintf(b, sizeof b, "framebuffer incomplete: 0x%04X", status);
					lastError = b;
				}
				framebuffers[key] = fbo;
				return fbo;
			}

			void Forget(const GLTexture* t)
			{
				for (auto it = framebuffers.begin(); it != framebuffers.end();)
				{
					if (std::find(it->first.begin(), it->first.end(), t) != it->first.end())
					{
						gl::DeleteFramebuffers(1, &it->second);
						if (cmd.passFbo == it->second) cmd.passFbo = 0;
						it = framebuffers.erase(it);
					}
					else ++it;
				}
				for (uint32_t i = 0; i < kTextureSlots; ++i)
					if (cmd.tex[i] == t) cmd.tex[i] = nullptr;
				for (uint32_t i = 0; i < kTextureSlots; ++i)
					if (t->id && cmd.boundTex[i] == t->id) cmd.boundTex[i] = 0;
			}

			// ----- resources
			std::unique_ptr<Swapchain> CreateSwapchain(const SwapchainDesc& d) override
			{
				auto* w = static_cast<SDL_Window*>(d.nativeWindow);
				if (!w) { lastError = "swapchain: no window"; return nullptr; }
				if (w != window && !SDL_GL_MakeCurrent(w, context)) { lastError = std::string("SDL_GL_MakeCurrent: ") + SDL_GetError(); return nullptr; }
				auto sc = std::make_unique<GLSwapchain>();
				sc->dev = this; sc->window = w; sc->desc = d;
				sc->back.dev = this;
				sc->back.desc.format = Format::RGBA8_UNorm;
				sc->back.desc.usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
				sc->back.desc.width = sc->back.desc.height = 0;
				sc->SetVsync(d.vsync);
				swap = sc.get();
				return sc;
			}

			std::unique_ptr<Buffer> CreateBuffer(const BufferDesc& d) override
			{
				auto b = std::make_unique<GLBuffer>();
				b->dev = this;
				b->desc = d; b->desc.initialData = nullptr;
				if (d.usage & BufferUsage::Uniform)
				{
					b->cpu.assign(d.size, 0);
					if (d.initialData) std::memcpy(b->cpu.data(), d.initialData, d.size);
					return b;
				}
				// WebGL2 never lets a buffer change between index and vertex data
				b->target = (d.usage & BufferUsage::Index) && !(d.usage & BufferUsage::Vertex) ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER;
				gl::GenBuffers(1, &b->id);
				if (b->target == GL_ELEMENT_ARRAY_BUFFER) { gl::BindVertexArray(vao); cmd.boundIB = 0; }
				gl::BindBuffer(b->target, b->id);
				gl::BufferData(b->target, GLsizeiptr(d.size), d.initialData, d.memory == MemoryUsage::Dynamic ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
				return b;
			}

			std::unique_ptr<Texture> CreateTexture(const TextureDesc& d, std::span<const SubresourceData> initial) override
			{
				auto t = std::make_unique<GLTexture>();
				t->dev = this;
				t->desc = d;
				t->gf = ToGL(d.format, caps.bcTextures);
				if (!t->gf.internal) { lastError = "texture format not supported"; return nullptr; }
				const uint32_t w = std::max(1u, d.width), h = std::max(1u, d.height);
				if (d.sampleCount > 1)
				{
					if (!(d.usage & (TextureUsage::RenderTarget | TextureUsage::DepthStencil)) || !SupportsSampleCount(d.format, d.sampleCount))
					{ lastError = "texture sample count not supported"; return nullptr; }
					gl::GenRenderbuffers(1, &t->rb);
					gl::BindRenderbuffer(GL_RENDERBUFFER, t->rb);
					gl::RenderbufferStorageMultisample(GL_RENDERBUFFER, d.sampleCount, t->gf.internal, GLsizei(w), GLsizei(h));
					return t;
				}
				t->target = d.type == TextureType::Cube ? GL_TEXTURE_CUBE_MAP : d.type == TextureType::Array2D ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
				const uint32_t levels = std::max(1u, d.mipLevels);
				gl::GenTextures(1, &t->id);
				gl::ActiveTexture(GL_TEXTURE0 + kUploadUnit);
				gl::BindTexture(t->target, t->id);
				if (t->target == GL_TEXTURE_2D_ARRAY)
					gl::TexStorage3D(t->target, GLsizei(levels), t->gf.internal, GLsizei(w), GLsizei(h), GLsizei(std::max(1u, d.layers)));
				else
					gl::TexStorage2D(t->target, GLsizei(levels), t->gf.internal, GLsizei(w), GLsizei(h));
				const GLenum err = gl::GetError();
				if (err != GL_NO_ERROR)
				{
					char b[80]; std::snprintf(b, sizeof b, "texture storage failed: 0x%04X", err);
					lastError = b;
					return nullptr;
				}
				const uint32_t layers = d.type == TextureType::Cube ? 6 : std::max(1u, d.layers);
				size_t i = 0;
				for (uint32_t layer = 0; layer < layers && i < initial.size(); ++layer)
					for (uint32_t mip = 0; mip < levels && i < initial.size(); ++mip, ++i)
						cmd.UpdateTexture(t.get(), mip, layer, initial[i], nullptr);
				return t;
			}

			std::unique_ptr<Sampler> CreateSampler(const SamplerDesc& d) override
			{
				auto s = std::make_unique<GLSampler>();
				gl::GenSamplers(1, &s->id);
				const bool minLinear = d.minFilter != Filter::Point, mipLinear = d.mipFilter != Filter::Point;
				const GLenum minF = minLinear ? (mipLinear ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST)
					: (mipLinear ? GL_NEAREST_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST);
				gl::SamplerParameteri(s->id, GL_TEXTURE_MIN_FILTER, GLint(minF));
				gl::SamplerParameteri(s->id, GL_TEXTURE_MAG_FILTER, d.magFilter == Filter::Point ? GL_NEAREST : GL_LINEAR);
				gl::SamplerParameteri(s->id, GL_TEXTURE_WRAP_S, GLint(ToGL(d.u)));
				gl::SamplerParameteri(s->id, GL_TEXTURE_WRAP_T, GLint(ToGL(d.v)));
				gl::SamplerParameteri(s->id, GL_TEXTURE_WRAP_R, GLint(ToGL(d.w)));
				gl::SamplerParameterf(s->id, GL_TEXTURE_MIN_LOD, 0.0f);
				gl::SamplerParameterf(s->id, GL_TEXTURE_MAX_LOD, d.maxLod);
				const bool aniso = d.minFilter == Filter::Anisotropic || d.magFilter == Filter::Anisotropic;
				if (anisotropy && aniso && d.maxAnisotropy > 1)
					gl::SamplerParameterf(s->id, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(float(d.maxAnisotropy), maxAnisotropy));
				// no LOD bias in OpenGL ES samplers: SamplerDesc::mipLodBias is ignored
				return s;
			}

			std::unique_ptr<Pipeline> CreatePipeline(const PipelineDesc& d) override
			{
				auto p = std::make_unique<GLPipeline>();
				p->dev = this;
				if (d.vertexShader.code.empty() && d.ffShadowReceiver)
				{
					p->program = PackProgram(0x100u | d.ffLayout, 32u + std::clamp<uint32_t>(d.ffStages, 1, 3));
					p->samplers = 4;
				}
				else if (d.vertexShader.code.empty())
				{
					p->program = PackProgram(d.ffLayout, d.ffPixelKey ? uint32_t(d.ffPixelKey) : std::clamp<uint32_t>(d.ffStages, 1, 3));
					p->samplers = d.ffPixelKey ? 1u : std::clamp<uint32_t>(d.ffStages, 1, 3);
				}
				else
				{
					if (d.vertexShader.format != ShaderFormat::GLSL || d.pixelShader.format != ShaderFormat::GLSL)
					{ lastError = "GLES3 needs GLSL ES 3.00 shaders"; return nullptr; }
					if (d.pixelShader.samplers > kTextureSlots) { lastError = "pixel shader sampler count exceeds texture slot capacity"; return nullptr; }
					p->program = Link(reinterpret_cast<const char*>(d.vertexShader.code.data()), d.vertexShader.code.size(),
						reinterpret_cast<const char*>(d.pixelShader.code.data()), d.pixelShader.code.size());
					p->ownsProgram = true;
					p->samplers = d.pixelShader.samplers;
				}
				if (!p->program) return nullptr;
				for (const VertexAttribute& a : d.layout.attributes)
					if (p->numAttrs < kMaxAttribs) p->attrs[p->numAttrs++] = a;
				p->strides = d.layout.strides;
				p->mode = ToGL(d.topology);
				p->blend = d.blend; p->depth = d.depthStencil; p->raster = d.raster;
				p->hasDepth = d.depthFormat != Format::Unknown;
				p->blendKey = BlendKey(d.blend);
				p->depthKey = DepthKey(d.depthStencil, p->hasDepth);
				p->hash = uint64_t(d.ffLayout) << 56 ^ uint64_t(d.ffStages) << 48 ^ uint64_t(reinterpret_cast<uintptr_t>(p.get()));
				return p;
			}

			CommandList& BeginFrame() override
			{
				cmd.ringOffset.clear();
				if (swap)
				{
					int w = 0, h = 0;
					SDL_GetWindowSizeInPixels(swap->window, &w, &h);
					TextureDesc& bd = swap->back.desc;
					if (w > 0 && h > 0 && (uint32_t(w) != bd.width || uint32_t(h) != bd.height || !swap->back.id))
					{
						swap->back.Release();
						bd.width = uint32_t(w); bd.height = uint32_t(h);
						auto t = CreateTexture(bd, {});
						if (t)
						{
							auto* gt = static_cast<GLTexture*>(t.get());
							swap->back.id = gt->id; swap->back.target = gt->target; swap->back.gf = gt->gf;
							gt->id = 0;   // ownership moves to the swapchain
						}
					}
				}
				return cmd;
			}

			void EndFrame() override
			{
				if (cmd.inPass) cmd.EndRenderPass();
				if (swap)
				{
					swap->presentedLast = false;
					if (swap->back.id)
					{
						const GLTexture* back = &swap->back;
						const GLuint fbo = Framebuffer(&back, 1, nullptr);
						const GLint w = GLint(back->desc.width), h = GLint(back->desc.height);
						gl::Disable(GL_SCISSOR_TEST);
						gl::ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
						gl::BindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
						gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
						// row 0 of the back buffer is the top row; the window's row 0 is the bottom
						gl::BlitFramebuffer(0, 0, w, h, 0, h, w, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
						gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
						cmd.InvalidateState();
						swap->presentedLast = SDL_GL_SwapWindow(swap->window);
					}
				}
				++frameSerial;
			}

			bool ReadTexture(Texture* texture, std::vector<uint8_t>& rgba) override
			{
				rgba.clear();
				auto* t = static_cast<GLTexture*>(texture);
				if (!t || !t->id) return false;
				const Format f = t->desc.format;
				if (f != Format::RGBA8_UNorm && f != Format::BGRA8_UNorm && f != Format::RGBA8_UNorm_sRGB && f != Format::BGRA8_UNorm_sRGB) return false;
				const GLTexture* c = t;
				const GLuint fbo = Framebuffer(&c, 1, nullptr);
				const uint32_t w = t->desc.width, h = t->desc.height;
				rgba.resize(size_t(w) * h * 4);
				gl::BindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
				gl::ReadPixels(0, 0, GLsizei(w), GLsizei(h), GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
				gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
				// BGRA textures are stored as RGBA (converted on upload): rows and channels already match
				return gl::GetError() == GL_NO_ERROR;
			}

			// Copies uniform data into the streaming buffer and returns its offset.
			uint32_t UploadUniform(const void* data, uint32_t size, bool& orphaned)
			{
				uint32_t at = (uniformAt + uniformAlign - 1) / uniformAlign * uniformAlign;
				gl::BindBuffer(GL_UNIFORM_BUFFER, uniformRing);
				orphaned = false;
				if (at + size > kUniformRingSize)
				{
					gl::BufferData(GL_UNIFORM_BUFFER, kUniformRingSize, nullptr, GL_STREAM_DRAW);
					at = 0;
					orphaned = true;
				}
				gl::BufferSubData(GL_UNIFORM_BUFFER, GLintptr(at), GLsizeiptr(size), data);
				uniformAt = at + size;
				return at;
			}
		};

		GLBuffer::~GLBuffer()
		{
			for (auto& u : dev->cmd.uniforms) if (u.buffer == this) u = {};
			for (auto& u : dev->cmd.uploaded) if (u.buffer == this) u = {};
			if (!id) return;
			for (auto*& b : dev->cmd.vb) if (b == this) b = nullptr;
			if (dev->cmd.ib == this) dev->cmd.ib = nullptr;
			if (dev->cmd.boundIB == id) dev->cmd.boundIB = 0;
			gl::DeleteBuffers(1, &id);
		}

		void GLTexture::Release()
		{
			if (dev && (id || rb)) dev->Forget(this);
			if (id) gl::DeleteTextures(1, &id);
			if (rb) gl::DeleteRenderbuffers(1, &rb);
			id = rb = 0;
		}

		GLPipeline::~GLPipeline()
		{
			if (dev->cmd.pipe == this) dev->cmd.pipe = nullptr;
			if (dev->cmd.appliedPipe == this) dev->cmd.appliedPipe = nullptr;
			if (ownsProgram && program)
			{
				if (dev->cmd.currentProgram == program) { gl::UseProgram(0); dev->cmd.currentProgram = 0; }
				gl::DeleteProgram(program);
			}
		}

		GLSwapchain::~GLSwapchain()
		{
			back.Release();
			if (dev)
			{
				if (dev->swap == this) dev->swap = nullptr;
				if (window != dev->window) SDL_GL_MakeCurrent(dev->window, dev->context);
			}
		}

		// ---------------------------------------------------------- command list implementation

		void GLCommandList::BeginRenderPass(const RenderPassDesc& p)
		{
			if (inPass) EndRenderPass();
			pass = p;
			inPass = true;
			passColorCount = 0;
			passColor = {};
			for (uint8_t i = 0; i < p.colorCount && i < 4; ++i)
			{
				Texture* t = p.color[i].target ? p.color[i].target : (i == 0 && dev->swap ? &dev->swap->back : nullptr);
				passColor[i] = static_cast<GLTexture*>(t);
				passColorCount = i + 1u;
			}
			passDepth = p.hasDepth ? static_cast<GLTexture*>(p.depth.target) : nullptr;
			const GLTexture* colors[4] = { passColor[0], passColor[1], passColor[2], passColor[3] };
			passFbo = dev->Framebuffer(colors, passColorCount, passDepth);
			gl::BindFramebuffer(GL_FRAMEBUFFER, passFbo);

			// clears ignore the pipeline's write masks and scissor
			gl::ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			gl::DepthMask(GL_TRUE);
			gl::StencilMask(0xFF);
			gl::Disable(GL_SCISSOR_TEST);
			appliedBlend = appliedDepth = ~0ull; appliedScissor = 0;
			GLenum discard[5]; GLsizei nd = 0;
			for (uint32_t i = 0; i < passColorCount; ++i)
			{
				if (!passColor[i]) continue;
				if (p.color[i].load == LoadOp::Clear) gl::ClearBufferfv(GL_COLOR, GLint(i), &p.color[i].clear.r);
				else if (p.color[i].load == LoadOp::DontCare) discard[nd++] = GL_COLOR_ATTACHMENT0 + i;
			}
			if (passDepth)
			{
				const bool stencil = passDepth->desc.format == Format::D24_UNorm_S8_UInt;
				if (p.depth.load == LoadOp::Clear)
				{
					if (stencil) gl::ClearBufferfi(GL_DEPTH_STENCIL, 0, p.depth.clearDepth, p.depth.clearStencil);
					else gl::ClearBufferfv(GL_DEPTH, 0, &p.depth.clearDepth);
				}
				else if (p.depth.load == LoadOp::DontCare) discard[nd++] = stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT;
			}
			if (nd) gl::InvalidateFramebuffer(GL_FRAMEBUFFER, nd, discard);

			// default viewport = first target, like the other backends
			const GLTexture* t0 = passColor[0] ? passColor[0] : passDepth;
			if (t0) SetViewport({ 0, 0, float(t0->desc.width), float(t0->desc.height), 0, 1 });
			haveScissor = false;
		}

		void GLCommandList::EndRenderPass()
		{
			if (!inPass) return;
			inPass = false;
			// multisample resolve
			for (uint32_t i = 0; i < passColorCount; ++i)
			{
				auto* resolve = static_cast<GLTexture*>(pass.color[i].resolveTarget);
				if (!passColor[i] || !resolve) continue;
				const GLTexture* src = passColor[i];
				const GLTexture* dst = resolve;
				const GLuint readFbo = dev->Framebuffer(&src, 1, nullptr);
				const GLuint drawFbo = dev->Framebuffer(&dst, 1, nullptr);
				const GLint w = GLint(src->desc.width), h = GLint(src->desc.height);
				gl::Disable(GL_SCISSOR_TEST); appliedScissor = 0;
				gl::BindFramebuffer(GL_READ_FRAMEBUFFER, readFbo);
				gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, drawFbo);
				gl::BlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
			}
			// contents that are not stored may be dropped (saves memory traffic on tiled GPUs)
			GLenum discard[5]; GLsizei nd = 0;
			for (uint32_t i = 0; i < passColorCount; ++i)
				if (passColor[i] && pass.color[i].store == StoreOp::DontCare) discard[nd++] = GL_COLOR_ATTACHMENT0 + i;
			if (passDepth && pass.depth.store == StoreOp::DontCare)
				discard[nd++] = passDepth->desc.format == Format::D24_UNorm_S8_UInt ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT;
			if (nd && passFbo)
			{
				gl::BindFramebuffer(GL_FRAMEBUFFER, passFbo);
				gl::InvalidateFramebuffer(GL_FRAMEBUFFER, nd, discard);
			}
			gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
			passFbo = 0;
		}

		void GLCommandList::SetUniforms(BindGroup g, Buffer* b, uint32_t offset, uint32_t size)
		{
			auto* buf = static_cast<GLBuffer*>(b);
			if (!buf || buf->cpu.empty()) return;
			const auto cap = buf->cpu.size();
			if (size > cap || offset > cap - size) { dev->lastError = "uniform buffer binding out of range"; return; }
			if (size == 0) size = uint32_t(cap - offset);
			uniforms[UniformSlot(g)] = { buf, offset, size, 0 };
		}

		uint32_t GLCommandList::UploadDynamic(Buffer* ring, const void* data, uint32_t size)
		{
			auto* b = static_cast<GLBuffer*>(ring);
			if (!b || !b->id) return UINT32_MAX;
			uint32_t& at = ringOffset[ring];
			const uint32_t start = (at + 15u) & ~15u;
			if (start + size > b->desc.size) return UINT32_MAX; // ring full for this frame
			if (b->target == GL_ELEMENT_ARRAY_BUFFER) { gl::BindVertexArray(dev->vao); boundIB = 0; }
			gl::BindBuffer(b->target, b->id);
			if (b->orphanedInFrame != dev->frameSerial)
			{
				// first write this frame: fresh storage, the GPU may still read last frame's
				gl::BufferData(b->target, GLsizeiptr(b->desc.size), nullptr, GL_STREAM_DRAW);
				b->orphanedInFrame = dev->frameSerial;
			}
			gl::BufferSubData(b->target, GLintptr(start), GLsizeiptr(size), data);
			at = start + size;
			attribsDirty = true;
			return start;
		}

		void GLCommandList::UpdateBuffer(Buffer* buf, const void* data, uint32_t size, uint32_t offset)
		{
			auto* b = static_cast<GLBuffer*>(buf);
			if (!b) return;
			if (!b->cpu.empty())
			{
				const auto cap = b->cpu.size();
				if (size > cap || offset > cap - size) { dev->lastError = "uniform buffer update out of range"; return; }
				std::memcpy(b->cpu.data() + offset, data, size);
				++b->version;
				return;
			}
			if (!b->id) return;
			if (b->target == GL_ELEMENT_ARRAY_BUFFER) { gl::BindVertexArray(dev->vao); boundIB = 0; }
			gl::BindBuffer(b->target, b->id);
			gl::BufferSubData(b->target, GLintptr(offset), GLsizeiptr(size), data);
		}

		void GLCommandList::UpdateTexture(Texture* tex, uint32_t mip, uint32_t layer, const SubresourceData& d, const Rect* r)
		{
			auto* t = static_cast<GLTexture*>(tex);
			if (!t || !t->id || !d.data) return;
			const uint32_t mw = std::max(1u, t->desc.width >> mip), mh = std::max(1u, t->desc.height >> mip);
			const uint32_t x = r ? uint32_t(r->left) : 0, y = r ? uint32_t(r->top) : 0;
			const uint32_t w = r ? uint32_t(r->right - r->left) : mw, h = r ? uint32_t(r->bottom - r->top) : mh;
			if (!w || !h) return;
			const GLFormat& gf = t->gf;
			const bool bc = IsBC(t->desc.format);
			const uint32_t blockBytes = bc ? (t->desc.format == Format::BC1_UNorm ? 8u : 16u) : 0u;
			const uint32_t srcPitch = d.rowPitch ? d.rowPitch : (bc ? (w + 3) / 4 * blockBytes : w * gf.bytes);
			const GLenum face = t->target == GL_TEXTURE_CUBE_MAP ? GLenum(GL_TEXTURE_CUBE_MAP_POSITIVE_X + layer) : t->target;

			std::vector<uint8_t> tmp;
			const uint8_t* src = static_cast<const uint8_t*>(d.data);
			GLint rowLength = 0;
			if (gf.compressed)
			{
				const uint32_t rowBytes = (w + 3) / 4 * blockBytes, rows = (h + 3) / 4;
				if (srcPitch != rowBytes)
				{
					tmp.resize(size_t(rowBytes) * rows);
					for (uint32_t i = 0; i < rows; ++i) std::memcpy(&tmp[size_t(i) * rowBytes], src + size_t(i) * srcPitch, rowBytes);
					src = tmp.data();
				}
				gl::ActiveTexture(GL_TEXTURE0 + kUploadUnit);
				gl::BindTexture(t->target, t->id);
				const GLsizei bytes = GLsizei(size_t(rowBytes) * rows);
				if (t->target == GL_TEXTURE_2D_ARRAY)
					gl::CompressedTexSubImage3D(t->target, GLint(mip), GLint(x), GLint(y), GLint(layer), GLsizei(w), GLsizei(h), 1, gf.internal, bytes, src);
				else
					gl::CompressedTexSubImage2D(face, GLint(mip), GLint(x), GLint(y), GLsizei(w), GLsizei(h), gf.internal, bytes, src);
				return;
			}
			switch (gf.convert)
			{
			case Convert::None:
				if (srcPitch != w * gf.bytes)
				{
					if (srcPitch % gf.bytes == 0) rowLength = GLint(srcPitch / gf.bytes);
					else
					{
						tmp.resize(size_t(w) * h * gf.bytes);
						for (uint32_t i = 0; i < h; ++i) std::memcpy(&tmp[size_t(i) * w * gf.bytes], src + size_t(i) * srcPitch, size_t(w) * gf.bytes);
						src = tmp.data();
					}
				}
				break;
			case Convert::SwapRB:
				tmp.resize(size_t(w) * h * 4);
				for (uint32_t i = 0; i < h; ++i)
					for (uint32_t k = 0; k < w; ++k)
					{
						const uint8_t* s = src + size_t(i) * srcPitch + size_t(k) * 4;
						uint8_t* o = &tmp[(size_t(i) * w + k) * 4];
						o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; o[3] = s[3];
					}
				src = tmp.data();
				break;
			case Convert::Rot1:
			case Convert::Rot4:
			{
				const unsigned n = gf.convert == Convert::Rot1 ? 1u : 4u;
				tmp.resize(size_t(w) * h * 2);
				for (uint32_t i = 0; i < h; ++i)
					for (uint32_t k = 0; k < w; ++k)
					{
						uint16_t v;
						std::memcpy(&v, src + size_t(i) * srcPitch + size_t(k) * 2, 2);
						v = uint16_t(v << n | v >> (16 - n));
						std::memcpy(&tmp[(size_t(i) * w + k) * 2], &v, 2);
					}
				src = tmp.data();
				break;
			}
			case Convert::DecodeBC:
				DecodeBC(t->desc.format, src, srcPitch, w, h, tmp);
				src = tmp.data();
				break;
			}
			gl::ActiveTexture(GL_TEXTURE0 + kUploadUnit);
			gl::BindTexture(t->target, t->id);
			if (rowLength) gl::PixelStorei(GL_UNPACK_ROW_LENGTH, rowLength);
			if (t->target == GL_TEXTURE_2D_ARRAY)
				gl::TexSubImage3D(t->target, GLint(mip), GLint(x), GLint(y), GLint(layer), GLsizei(w), GLsizei(h), 1, gf.format, gf.type, src);
			else
				gl::TexSubImage2D(face, GLint(mip), GLint(x), GLint(y), GLsizei(w), GLsizei(h), gf.format, gf.type, src);
			if (rowLength) gl::PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		}

		void GLCommandList::ApplyState()
		{
			const GLPipeline& p = *pipe;
			if (p.blendKey != appliedBlend)
			{
				const BlendState& b = p.blend;
				if (b.enable)
				{
					gl::Enable(GL_BLEND);
					gl::BlendFuncSeparate(ToGL(b.src), ToGL(b.dst), ToGL(b.srcAlpha), ToGL(b.dstAlpha));
					gl::BlendEquationSeparate(ToGL(b.op), ToGL(b.opAlpha));
				}
				else gl::Disable(GL_BLEND);
				gl::ColorMask(GLboolean(b.writeMask & 1), GLboolean((b.writeMask >> 1) & 1), GLboolean((b.writeMask >> 2) & 1), GLboolean((b.writeMask >> 3) & 1));
				appliedBlend = p.blendKey;
			}
			if (p.depthKey != appliedDepth)
			{
				const DepthStencilState& d = p.depth;
				if (p.hasDepth && d.depthTest) { gl::Enable(GL_DEPTH_TEST); gl::DepthFunc(ToGL(d.depthFunc)); }
				else gl::Disable(GL_DEPTH_TEST);
				gl::DepthMask(p.hasDepth && d.depthWrite ? GL_TRUE : GL_FALSE);
				if (p.hasDepth && d.stencil)
				{
					gl::Enable(GL_STENCIL_TEST);
					gl::StencilFunc(ToGL(d.stencilFunc), stencilRef, d.stencilRead);
					gl::StencilOp(ToGL(d.stencilFail), ToGL(d.stencilDepthFail), ToGL(d.stencilPass));
					gl::StencilMask(d.stencilWrite);
				}
				else gl::Disable(GL_STENCIL_TEST);
				appliedDepth = p.depthKey;
			}
			const RasterState& r = p.raster;
			uint64_t rasterKey = uint64_t(r.cull) | uint64_t(r.frontCounterClockwise) << 2;
			uint32_t bias, slope;
			const float fb = float(r.depthBias);
			std::memcpy(&bias, &fb, 4); std::memcpy(&slope, &r.slopeScaledDepthBias, 4);
			rasterKey ^= uint64_t(bias) << 3 ^ uint64_t(slope) << 31;
			if (rasterKey != appliedRaster)
			{
				if (r.cull == CullMode::None) gl::Disable(GL_CULL_FACE);
				else { gl::Enable(GL_CULL_FACE); gl::CullFace(r.cull == CullMode::Front ? GL_FRONT : GL_BACK); }
				// y is negated in the vertex shader: the winding seen by GL is the mirror image
				gl::FrontFace(r.frontCounterClockwise ? GL_CW : GL_CCW);
				if (r.depthBias != 0 || r.slopeScaledDepthBias != 0)
				{
					gl::Enable(GL_POLYGON_OFFSET_FILL);
					gl::PolygonOffset(r.slopeScaledDepthBias, float(r.depthBias));
				}
				else gl::Disable(GL_POLYGON_OFFSET_FILL);
				// FillMode::Wireframe has no OpenGL ES equivalent and draws solid
				appliedRaster = rasterKey;
			}
		}

		bool GLCommandList::Prepare(int32_t baseVertex)
		{
			if (!pipe || !inPass) return false;
			if (pipe != appliedPipe)
			{
				if (pipe->program != currentProgram) { gl::UseProgram(pipe->program); currentProgram = pipe->program; }
				ApplyState();
				appliedPipe = pipe;
				attribsDirty = true;
			}
			else if (appliedDepth == ~0ull || appliedBlend == ~0ull || appliedRaster == ~0ull) ApplyState();

			// scissor: only pipelines with RasterState::scissor use the rectangle
			const bool sc = pipe->raster.scissor && haveScissor;
			if (sc)
			{
				if (appliedScissor != 1) { gl::Enable(GL_SCISSOR_TEST); appliedScissor = 1; appliedScissorRect = { -1, -1, -1, -1 }; }
				if (std::memcmp(&appliedScissorRect, &scissor, sizeof scissor) != 0)
				{
					gl::Scissor(scissor.left, scissor.top, scissor.right - scissor.left, scissor.bottom - scissor.top);
					appliedScissorRect = scissor;
				}
			}
			else if (appliedScissor != 0) { gl::Disable(GL_SCISSOR_TEST); appliedScissor = 0; }

			// uniforms
			for (uint32_t pass2 = 0; pass2 < 2; ++pass2)
			{
				bool restart = false;
				for (uint32_t s = 0; s < kUniformSlots && !restart; ++s)
				{
					UniformBinding u = uniforms[s];
					if (!u.buffer) continue;
					u.version = u.buffer->version;
					const UniformBinding& last = uploaded[s];
					if (last.buffer == u.buffer && last.version == u.version && last.offset == u.offset && last.size == u.size) continue;
					bool orphaned = false;
					const uint32_t at = dev->UploadUniform(u.buffer->cpu.data() + u.offset, u.size, orphaned);
					gl::BindBufferRange(GL_UNIFORM_BUFFER, s, dev->uniformRing, GLintptr(at), GLsizeiptr(u.size));
					if (orphaned)
					{
						// the other slots pointed into the old storage
						for (auto& x : uploaded) x = {};
						restart = s != 0;
					}
					uploaded[s] = u;
				}
				if (!restart) break;
			}

			// textures and samplers
			for (uint32_t i = 0; i < pipe->samplers && i < kTextureSlots; ++i)
			{
				GLTexture* t = tex[i] && tex[i]->id ? tex[i] : &dev->white;
				if (boundTex[i] != t->id)
				{
					gl::ActiveTexture(GL_TEXTURE0 + i);
					gl::BindTexture(t->target, t->id);
					boundTex[i] = t->id;
				}
				const GLuint s = smp[i] ? smp[i]->id : dev->defaultSampler.id;
				if (boundSmp[i] != s) { gl::BindSampler(i, s); boundSmp[i] = s; }
			}

			// vertex attributes (OpenGL ES 3.0 has no base vertex: the pointers move instead)
			if (attribsDirty || attribsBase != baseVertex)
			{
				uint32_t enabled = 0;
				for (uint32_t i = 0; i < pipe->numAttrs; ++i)
				{
					const VertexAttribute& a = pipe->attrs[i];
					GLBuffer* b = a.slot < 4 ? vb[a.slot] : nullptr;
					if (!b || !b->id) continue;
					const uint32_t loc = Location(a.semantic);
					const AttribFormat af = ToGL(a.format);
					const uint32_t stride = pipe->strides[a.slot];
					const intptr_t off = intptr_t(vbOffset[a.slot]) + a.offset + intptr_t(baseVertex) * stride;
					gl::BindBuffer(GL_ARRAY_BUFFER, b->id);
					gl::VertexAttribPointer(loc, af.size, af.type, af.normalized, GLsizei(stride), reinterpret_cast<const void*>(off));
					enabled |= 1u << loc;
				}
				for (uint32_t loc = 0; loc < kMaxAttribs; ++loc)
				{
					const uint32_t bit = 1u << loc;
					if ((enabled & bit) && !(enabledAttribs & bit)) gl::EnableVertexAttribArray(loc);
					else if (!(enabled & bit) && (enabledAttribs & bit)) gl::DisableVertexAttribArray(loc);
				}
				enabledAttribs = enabled;
				attribsDirty = false;
				attribsBase = baseVertex;
			}
			return true;
		}

		void GLCommandList::Draw(uint32_t vc, uint32_t fv, uint32_t ic, uint32_t fi)
		{
			(void)fi; // no first instance in OpenGL ES 3.0
			if (!Prepare(0)) return;
			if (ic > 1) gl::DrawArraysInstanced(pipe->mode, GLint(fv), GLsizei(vc), GLsizei(ic));
			else gl::DrawArrays(pipe->mode, GLint(fv), GLsizei(vc));
		}

		void GLCommandList::DrawIndexed(uint32_t ic, uint32_t fi, int32_t bv, uint32_t inst, uint32_t finst)
		{
			(void)finst;
			if (!ib || !ib->id || !Prepare(bv)) return;
			if (boundIB != ib->id) { gl::BindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib->id); boundIB = ib->id; }
			const uint32_t size = ibType == IndexType::UInt16 ? 2 : 4;
			const GLenum type = ibType == IndexType::UInt16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
			const void* offset = reinterpret_cast<const void*>(uintptr_t(ibOffset) + uintptr_t(fi) * size);
			if (inst > 1) gl::DrawElementsInstanced(pipe->mode, GLsizei(ic), type, offset, GLsizei(inst));
			else gl::DrawElements(pipe->mode, GLsizei(ic), type, offset);
		}

		bool HasExtension(const char* part)
		{
			GLint n = 0;
			gl::GetIntegerv(GL_NUM_EXTENSIONS, &n);
			for (GLint i = 0; i < n; ++i)
			{
				const char* e = reinterpret_cast<const char*>(gl::GetStringi(GL_EXTENSIONS, GLuint(i)));
				if (e && std::strstr(e, part)) return true;
			}
			return false;
		}
	}

	std::unique_ptr<Device> CreateGLES3Device(const DeviceDesc& desc, std::string* error)
	{
		auto fail = [&](const std::string& e) -> std::unique_ptr<Device> { if (error) *error = e; return nullptr; };
		if (!SDL_WasInit(SDL_INIT_VIDEO) && !SDL_InitSubSystem(SDL_INIT_VIDEO)) return fail(std::string("SDL_Init: ") + SDL_GetError());

		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
		SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
		SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);    // drawing goes into framebuffer objects
		SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
		if (desc.debug) SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);

		auto dev = std::make_unique<GLES3Device>();
		dev->cmd.dev = dev.get();
		dev->window = static_cast<SDL_Window*>(desc.window);
		if (!dev->window)
		{
			dev->window = SDL_CreateWindow("m2mp-gles3", 1, 1, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
			if (!dev->window) return fail(std::string("SDL_CreateWindow: ") + SDL_GetError());
			dev->ownsWindow = true;
		}
		dev->context = SDL_GL_CreateContext(dev->window);
		if (!dev->context) return fail(std::string("SDL_GL_CreateContext: ") + SDL_GetError());
		if (!SDL_GL_MakeCurrent(dev->window, dev->context)) return fail(std::string("SDL_GL_MakeCurrent: ") + SDL_GetError());
		const char* missing = nullptr;
		if (!gl::Load([](const char* n) { return reinterpret_cast<void*>(SDL_GL_GetProcAddress(n)); }, &missing))
			return fail(std::string("OpenGL ES 3.0 function missing: ") + (missing ? missing : "?"));
		if (!dev->LoadPack(desc.shaderPack)) return fail(dev->lastError);

		DeviceCaps& c = dev->caps;
#if defined(__EMSCRIPTEN__)
		c.apiName = "webgl2";
#else
		c.apiName = "gles3";
#endif
		const char* renderer = reinterpret_cast<const char*>(gl::GetString(GL_RENDERER));
		c.adapterName = renderer ? renderer : "OpenGL ES 3.0";
		c.featureLevel = FeatureLevel::Level_10_0;    // Profile::Performance by default
		GLint maxTex = 2048; gl::GetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
		c.maxTextureSize = uint32_t(maxTex);
		c.instancing = true;
		c.computeShaders = false;
		c.depthTextureSampling = true;
		c.samplerBorder = false;
		c.bcTextures = HasExtension("compressed_texture_s3tc") || HasExtension("texture_compression_s3tc") ||
			(HasExtension("texture_compression_dxt1") && HasExtension("texture_compression_dxt3") && HasExtension("texture_compression_dxt5"));
		// hint "M2MP_GLES3_DECODE_BC" = 1: decode BC1/2/3 on the CPU as on devices without S3TC (tests)
		if (SDL_GetHintBoolean("M2MP_GLES3_DECODE_BC", false)) c.bcTextures = false;
		dev->anisotropy = HasExtension("texture_filter_anisotropic");
		if (dev->anisotropy) gl::GetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &dev->maxAnisotropy);
		gl::GetIntegerv(GL_MAX_SAMPLES, &dev->maxSamples);
		GLint align = 256; gl::GetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &align);
		dev->uniformAlign = uint32_t(std::max(align, 16));

		gl::PixelStorei(GL_UNPACK_ALIGNMENT, 1);
		gl::PixelStorei(GL_PACK_ALIGNMENT, 1);
		gl::GenVertexArrays(1, &dev->vao);
		gl::BindVertexArray(dev->vao);
		gl::GenBuffers(1, &dev->uniformRing);
		gl::BindBuffer(GL_UNIFORM_BUFFER, dev->uniformRing);
		gl::BufferData(GL_UNIFORM_BUFFER, kUniformRingSize, nullptr, GL_STREAM_DRAW);
		dev->cmd.InvalidateState();

		// 1x1 white texture for unbound stages (Direct3D 9 reads white there) and a default sampler
		TextureDesc wd; wd.format = Format::RGBA8_UNorm; wd.width = wd.height = 1;
		const uint32_t px = 0xFFFFFFFFu;
		const SubresourceData sd{ &px, 4, 4 };
		auto w = dev->CreateTexture(wd, std::span<const SubresourceData>(&sd, 1));
		auto s = dev->CreateSampler(SamplerDesc{});
		if (!w || !s) return fail(dev->lastError);
		auto* wt = static_cast<GLTexture*>(w.get());
		dev->white.dev = dev.get(); dev->white.desc = wt->desc; dev->white.id = wt->id; dev->white.target = wt->target; dev->white.gf = wt->gf;
		wt->id = 0;
		dev->defaultSampler.id = static_cast<GLSampler*>(s.get())->id;
		static_cast<GLSampler*>(s.get())->id = 0;
		const GLenum err = gl::GetError();
		if (err != GL_NO_ERROR) { char b[64]; std::snprintf(b, sizeof b, "OpenGL ES setup error 0x%04X", err); return fail(b); }
		return dev;
	}
}
