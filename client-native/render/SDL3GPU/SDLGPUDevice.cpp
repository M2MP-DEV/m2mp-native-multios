// SPDX-License-Identifier: MIT
// SDLGPUDevice.cpp - SDL3 GPU backend of the RHI, see SDLGPUDevice.h.
#include "SDLGPUDevice.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <unordered_map>

namespace rhi::sdlgpu
{
	namespace
	{
		constexpr uint32_t kUniformSlots = 3;      // Object, Material, Frame
		constexpr uint32_t kTextureSlots = 4;
		constexpr uint32_t kTransferChunk = 16u << 20;

		uint32_t UniformSlot(BindGroup g)
		{
			switch (g)
			{
			case BindGroup::Object: return 0;   // FFTransforms (b0)
			case BindGroup::Material: return 1; // FFState (b1)
			default: return 2;
			}
		}

		// ---------------------------------------------------------- format tables

		SDL_GPUTextureFormat ToSDL(Format f)
		{
			switch (f)
			{
			case Format::RGBA8_UNorm: return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
			case Format::RGBA8_UNorm_sRGB: return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
			case Format::BGRA8_UNorm: return SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
			case Format::BGRA8_UNorm_sRGB: return SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB;
			case Format::B5G6R5_UNorm: return SDL_GPU_TEXTUREFORMAT_B5G6R5_UNORM;
			case Format::B5G5R5A1_UNorm: return SDL_GPU_TEXTUREFORMAT_B5G5R5A1_UNORM;
			case Format::B4G4R4A4_UNorm: return SDL_GPU_TEXTUREFORMAT_B4G4R4A4_UNORM;
			case Format::RGB10A2_UNorm: return SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM;
			case Format::RGBA16_Float: return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
			case Format::R8_UNorm: return SDL_GPU_TEXTUREFORMAT_R8_UNORM;
			case Format::R16_Float: return SDL_GPU_TEXTUREFORMAT_R16_FLOAT;
			case Format::R32_Float: return SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
			case Format::BC1_UNorm: return SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM;
			case Format::BC2_UNorm: return SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM;
			case Format::BC3_UNorm: return SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM;
			case Format::D16_UNorm: return SDL_GPU_TEXTUREFORMAT_D16_UNORM;
			case Format::D24_UNorm_S8_UInt: return SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
			case Format::D32_Float: return SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
			default: return SDL_GPU_TEXTUREFORMAT_INVALID;
			}
		}

		Format FromSDL(SDL_GPUTextureFormat f)
		{
			switch (f)
			{
			case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM: return Format::RGBA8_UNorm;
			case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB: return Format::RGBA8_UNorm_sRGB;
			case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM: return Format::BGRA8_UNorm;
			case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB: return Format::BGRA8_UNorm_sRGB;
			case SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM: return Format::RGB10A2_UNorm;
			case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT: return Format::RGBA16_Float;
			default: return Format::Unknown;
			}
		}

		bool IsDepth(Format f) { return f == Format::D16_UNorm || f == Format::D24_UNorm_S8_UInt || f == Format::D32_Float; }
		bool IsBC(Format f) { return f == Format::BC1_UNorm || f == Format::BC2_UNorm || f == Format::BC3_UNorm; }
		SDL_GPUSampleCount ToSamples(uint8_t n)
		{
			switch (n) { case 2: return SDL_GPU_SAMPLECOUNT_2; case 4: return SDL_GPU_SAMPLECOUNT_4; case 8: return SDL_GPU_SAMPLECOUNT_8; default: return SDL_GPU_SAMPLECOUNT_1; }
		}

		SDL_GPUBlendFactor ToSDL(Blend b)
		{
			static const SDL_GPUBlendFactor t[] = {
				SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_SRC_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR,
				SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA,
				SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR, SDL_GPU_BLENDFACTOR_CONSTANT_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR };
			return t[size_t(b) < std::size(t) ? size_t(b) : 1];
		}
		SDL_GPUBlendOp ToSDL(BlendOp o) { return SDL_GPUBlendOp(int(o) + 1); }
		SDL_GPUCompareOp ToSDL(CompareFunc c) { return SDL_GPUCompareOp(int(c) + 1); }
		SDL_GPUStencilOp ToSDL(StencilOp s) { return SDL_GPUStencilOp(int(s) + 1); }

		SDL_GPUPrimitiveType ToSDL(PrimitiveTopology t)
		{
			switch (t)
			{
			case PrimitiveTopology::PointList: return SDL_GPU_PRIMITIVETYPE_POINTLIST;
			case PrimitiveTopology::LineList: return SDL_GPU_PRIMITIVETYPE_LINELIST;
			case PrimitiveTopology::LineStrip: return SDL_GPU_PRIMITIVETYPE_LINESTRIP;
			case PrimitiveTopology::TriangleStrip: return SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
			default: return SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
			}
		}

		SDL_GPUVertexElementFormat ToSDL(VertexFormat f)
		{
			switch (f)
			{
			case VertexFormat::Float2: return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
			case VertexFormat::Float3: return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
			case VertexFormat::Float4: return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
			case VertexFormat::UByte4: return SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4;
			default: return SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM; // UByte4_UNorm, Color_BGRA8 (shader swizzles)
			}
		}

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

		SDL_GPUSamplerAddressMode ToSDL(AddressMode m)
		{
			switch (m)
			{
			case AddressMode::Mirror: return SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT;
			case AddressMode::Clamp: case AddressMode::Border: return SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
			default: return SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
			}
		}

		// ---------------------------------------------------------- objects

		class SDLBuffer final : public Buffer
		{
		public:
			SDL_GPUDevice* gpu = nullptr;
			BufferDesc desc;
			SDL_GPUBuffer* buffer = nullptr;   // vertex/index/storage
			std::vector<uint8_t> cpu;          // uniform buffers live on the CPU only
			uint64_t usedInPass = 0;           // pass serial of the last draw that read it
			uint64_t cycledInFrame = 0;        // frame serial of the last cycled upload
			~SDLBuffer() override { if (buffer) SDL_ReleaseGPUBuffer(gpu, buffer); }
			const BufferDesc& Desc() const override { return desc; }
		};

		class SDLTexture final : public Texture
		{
		public:
			SDL_GPUDevice* gpu = nullptr;
			TextureDesc desc;
			SDL_GPUTexture* texture = nullptr;
			SDL_GPUTextureFormat sdlFormat = SDL_GPU_TEXTUREFORMAT_INVALID;
			bool owned = true;
			uint64_t usedInPass = 0;
			~SDLTexture() override { if (texture && owned) SDL_ReleaseGPUTexture(gpu, texture); }
			const TextureDesc& Desc() const override { return desc; }
		};

		class SDLSampler final : public Sampler
		{
		public:
			SDL_GPUDevice* gpu = nullptr;
			SDL_GPUSampler* sampler = nullptr;
			~SDLSampler() override { if (sampler) SDL_ReleaseGPUSampler(gpu, sampler); }
		};

		class SDLPipeline final : public Pipeline
		{
		public:
			SDL_GPUDevice* gpu = nullptr;
			SDL_GPUGraphicsPipeline* pipeline = nullptr;
			uint64_t hash = 0;
			~SDLPipeline() override { if (pipeline) SDL_ReleaseGPUGraphicsPipeline(gpu, pipeline); }
			uint32_t numSamplers = 0;
			bool scissor = false;
			uint64_t Hash() const override { return hash; }
		};

		class SDLDevice;

		// ---------------------------------------------------------- swapchain

		class SDLSwapchain final : public Swapchain
		{
		public:
			SDLDevice* dev = nullptr;
			SDL_Window* window = nullptr;
			SwapchainDesc desc;
			SDLTexture back;                   // wraps the texture acquired for this frame
			ColorSpace colorSpace = ColorSpace::SRGB;
			DisplayHdrInfo hdr;
			bool presentedLast = false;

			~SDLSwapchain() override;
			bool Resize(uint32_t w, uint32_t h) override { desc.width = w; desc.height = h; return true; }
			bool Present() override { return presentedLast; } // SDL presents on submit (EndFrame)
			void SetVsync(bool on) override;
			Texture* BackBuffer() override { return &back; }
			Format BackBufferFormat() const override { return back.desc.format; }
			ColorSpace ActiveColorSpace() const override { return colorSpace; }
			DisplayHdrInfo HdrInfo() const override { return hdr; }
			uint32_t Width() const override { int w = 0, h = 0; SDL_GetWindowSizeInPixels(window, &w, &h); return uint32_t(w); }
			uint32_t Height() const override { int w = 0, h = 0; SDL_GetWindowSizeInPixels(window, &w, &h); return uint32_t(h); }
		};

		// ---------------------------------------------------------- command list (record and replay)

		struct Cmd
		{
			enum Type : uint8_t { Pipeline_, Viewport_, Scissor_, BlendFactor_, StencilRef_, VB, IB, Uniforms, Tex, Smp, Draw_, DrawIndexed_ } type;
			void* ptr = nullptr;
			uint32_t a = 0, b = 0, c = 0, d = 0;
			int32_t e = 0;
			float f[6]{};
		};

		struct Copy
		{
			enum Type : uint8_t { ToBuffer, ToTexture } type;
			uint32_t chunk = 0, srcOffset = 0;
			SDL_GPUBuffer* buffer = nullptr; uint32_t dstOffset = 0, size = 0; bool cycle = false;
			SDL_GPUTexture* texture = nullptr; uint32_t mip = 0, layer = 0, x = 0, y = 0, w = 0, h = 0, pixelsPerRow = 0;
		};

		class SDLCommandList final : public CommandList
		{
		public:
			SDLDevice* dev = nullptr;

			void BeginRenderPass(const RenderPassDesc& pass) override;
			void EndRenderPass() override;
			void SetPipeline(Pipeline* p) override { Rec({ Cmd::Pipeline_, p }); }
			void SetViewport(const Viewport& v) override { Cmd c{ Cmd::Viewport_ }; c.f[0] = v.x; c.f[1] = v.y; c.f[2] = v.width; c.f[3] = v.height; c.f[4] = v.minDepth; c.f[5] = v.maxDepth; Rec(c); }
			void SetScissor(const Rect& r) override { Cmd c{ Cmd::Scissor_ }; c.a = uint32_t(r.left); c.b = uint32_t(r.top); c.c = uint32_t(r.right - r.left); c.d = uint32_t(r.bottom - r.top); Rec(c); }
			void SetBlendFactor(const Color& k) override { Cmd c{ Cmd::BlendFactor_ }; c.f[0] = k.r; c.f[1] = k.g; c.f[2] = k.b; c.f[3] = k.a; Rec(c); }
			void SetStencilRef(uint8_t ref) override { Cmd c{ Cmd::StencilRef_ }; c.a = ref; Rec(c); }
			void SetVertexBuffer(uint32_t slot, Buffer* b, uint32_t offset) override { Cmd c{ Cmd::VB, b }; c.a = slot; c.b = offset; if (slot < 4) curVB[slot] = b; Rec(c); }
			void SetIndexBuffer(Buffer* b, IndexType t, uint32_t offset) override { Cmd c{ Cmd::IB, b }; c.a = uint32_t(t); c.b = offset; curIB = b; Rec(c); }
			void SetUniforms(BindGroup g, Buffer* b, uint32_t offset, uint32_t size) override;
			void SetTexture(BindGroup, uint32_t slot, Texture* t) override { Cmd c{ Cmd::Tex, t }; c.a = slot; if (slot < kTextureSlots) curTex[slot] = t; Rec(c); }
			void SetSampler(BindGroup, uint32_t slot, Sampler* s) override { Cmd c{ Cmd::Smp, s }; c.a = slot; Rec(c); }
			uint32_t UploadDynamic(Buffer* ring, const void* data, uint32_t size) override;
			void UpdateBuffer(Buffer* b, const void* data, uint32_t size, uint32_t offset) override;
			void UpdateTexture(Texture* t, uint32_t mip, uint32_t layer, const SubresourceData& d, const Rect* r) override;
			void Draw(uint32_t vc, uint32_t fv, uint32_t ic, uint32_t fi) override;
			void DrawIndexed(uint32_t ic, uint32_t fi, int32_t bv, uint32_t inst, uint32_t finst) override;

			// internal
			void Rec(const Cmd& c) { cmds.push_back(c); }
			void Flush(bool endOfPass);          // copy pass + replay of the recorded pass
			void MarkUsed();
			bool StageCopy(const void* data, uint32_t size, Copy& c);

			bool inPass = false;
			RenderPassDesc pass{};
			uint64_t passSerial = 1;
			std::vector<Cmd> cmds;
			std::vector<uint8_t> uniformArena;
			Cmd curUniforms[kUniformSlots]{};
			std::vector<Copy> copies;
			// state seen while recording (for MarkUsed / hazards)
			Buffer* curVB[4]{}; Buffer* curIB = nullptr; Texture* curTex[kTextureSlots]{};
			// ring offsets of UploadDynamic, reset per frame
			std::unordered_map<Buffer*, uint32_t> ringOffset;
		};

		// ---------------------------------------------------------- shader pack

		struct PackEntry { uint32_t key; uint8_t stage, format, samplers, ubos; char entry[16]; uint32_t offset, size; };

		// ---------------------------------------------------------- device

		class SDLDevice final : public Device
		{
		public:
			SDL_GPUDevice* gpu = nullptr;
			DeviceCaps caps;
			std::string lastError;
			SDLCommandList cmd;
			SDL_GPUCommandBuffer* cb = nullptr;
			SDLSwapchain* swap = nullptr;
			uint64_t frameSerial = 1;
			// m2mp: GPU time per frame (SetGpuTiming)
			bool gpuTiming = false;
			double gpuTimeSum = 0.0;
			uint32_t gpuTimeFrames = 0;
			ShaderFormat packFormat = ShaderFormat::DXIL;
			SDL_GPUShaderFormat sdlShaderFormat = SDL_GPU_SHADERFORMAT_DXIL;
			std::vector<uint8_t> pack;
			std::vector<PackEntry> packEntries;
			std::unordered_map<uint32_t, SDL_GPUShader*> shaders;  // (stage << 16) | key
			std::vector<SDL_GPUTransferBuffer*> chunks;             // upload transfer buffers
			std::vector<uint32_t> chunkSize;
			uint32_t chunkUsed = 0;                                 // bytes used in chunks.back()
			bool chunkFresh = true;                                 // next map of chunk 0 cycles
			SDLTexture white;
			SDLSampler defaultSampler;
			bool d24s8 = true;

			~SDLDevice() override
			{
				if (!gpu) return;
				SDL_WaitForGPUIdle(gpu);
				for (auto& s : shaders) SDL_ReleaseGPUShader(gpu, s.second);
				for (auto* c : chunks) SDL_ReleaseGPUTransferBuffer(gpu, c);
				if (white.texture) SDL_ReleaseGPUTexture(gpu, white.texture);
				if (defaultSampler.sampler) SDL_ReleaseGPUSampler(gpu, defaultSampler.sampler);
				white.texture = nullptr; defaultSampler.sampler = nullptr;
				SDL_DestroyGPUDevice(gpu);
			}

			const DeviceCaps& Caps() const override { return caps; }
			Backend GetBackend() const override { return Backend::SDL3GPU; }
			const std::string& LastError() const override { return lastError; }
			bool SupportsSampleCount(Format format, uint8_t samples) const override
			{
				if (samples != 1 && samples != 2 && samples != 4 && samples != 8) return false;
				const bool depth = IsDepth(format);
				const SDL_GPUTextureFormat actual = format == Format::D24_UNorm_S8_UInt && !d24s8
					? SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT : ToSDL(format);
				return actual != SDL_GPU_TEXTUREFORMAT_INVALID &&
					SDL_GPUTextureSupportsFormat(gpu, actual, SDL_GPU_TEXTURETYPE_2D,
						depth ? SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET : SDL_GPU_TEXTUREUSAGE_COLOR_TARGET) &&
					SDL_GPUTextureSupportsSampleCount(gpu, actual, ToSamples(samples));
			}

			bool Fail(const char* what) { lastError = std::string(what) + ": " + SDL_GetError(); return false; }

			SDL_GPUTextureFormat Actual(Format f, bool depthTarget)
			{
				if (f == Format::D24_UNorm_S8_UInt && depthTarget && !d24s8) return SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
				return ToSDL(f);
			}

			bool HasShaderVariant(uint8_t stage, uint32_t key) const override
			{
				for (const PackEntry& e : packEntries)
					if (e.stage == stage && e.key == key) return true;
				return false;
			}

			bool LoadPack(const char* folder)
			{
				const char* ext = packFormat == ShaderFormat::DXIL ? "dxil" : packFormat == ShaderFormat::SPIRV ? "spirv" : "msl";
				std::string path = std::string(folder ? folder : ".") + "/ff_uber." + ext + ".pack";
				std::ifstream f(path, std::ios::binary);
				if (!f) { lastError = "shader pack not found: " + path; return false; }
				pack.assign(std::istreambuf_iterator<char>(f), {});
				if (pack.size() < 12 || std::memcmp(pack.data(), "M2SH", 4) != 0) { lastError = "bad shader pack: " + path; return false; }
				uint32_t version, count;
				std::memcpy(&version, pack.data() + 4, 4); std::memcpy(&count, pack.data() + 8, 4);
				if (version != 1 || pack.size() < 12 + size_t(count) * 32) { lastError = "shader pack version: " + path; return false; }
				packEntries.resize(count);
				for (uint32_t i = 0; i < count; ++i)
				{
					const uint8_t* p = pack.data() + 12 + i * 32;
					PackEntry& e = packEntries[i];
					std::memcpy(&e.key, p, 4); e.stage = p[4]; e.format = p[5]; e.samplers = p[6]; e.ubos = p[7];
					std::memcpy(e.entry, p + 8, 16); e.entry[15] = 0;
					std::memcpy(&e.offset, p + 24, 4); std::memcpy(&e.size, p + 28, 4);
					if (size_t(e.offset) + e.size > pack.size()) { lastError = "shader pack truncated"; return false; }
				}
				return true;
			}

			SDL_GPUShader* PackShader(uint8_t stage, uint32_t key)
			{
				const uint32_t id = (uint32_t(stage) << 16) | key;
				if (auto it = shaders.find(id); it != shaders.end()) return it->second;
				for (const PackEntry& e : packEntries)
				{
					if (e.stage != stage || e.key != key) continue;
					SDL_GPUShaderCreateInfo si{};
					si.code = pack.data() + e.offset; si.code_size = e.size;
					si.entrypoint = e.entry; si.format = sdlShaderFormat;
					si.stage = stage == 0 ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT;
					si.num_samplers = e.samplers; si.num_uniform_buffers = e.ubos;
					SDL_GPUShader* s = SDL_CreateGPUShader(gpu, &si);
					if (!s) { Fail("SDL_CreateGPUShader"); return nullptr; }
					shaders[id] = s;
					return s;
				}
				lastError = "shader variant missing in pack: stage " + std::to_string(stage) + " key " + std::to_string(key);
				return nullptr;
			}

			std::unique_ptr<Swapchain> CreateSwapchain(const SwapchainDesc& d) override
			{
				auto* window = static_cast<SDL_Window*>(d.nativeWindow);
				if (!window || !SDL_ClaimWindowForGPUDevice(gpu, window)) { Fail("SDL_ClaimWindowForGPUDevice"); return nullptr; }
				auto sc = std::make_unique<SDLSwapchain>();
				sc->dev = this; sc->window = window; sc->desc = d;
				sc->back.owned = false;
				sc->back.desc.usage = TextureUsage::RenderTarget;

				SDL_GPUSwapchainComposition comp = SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
				if (d.hdr != HdrMode::Off)
				{
					const SDL_PropertiesID wp = SDL_GetWindowProperties(window);
					sc->hdr.supported = SDL_GetBooleanProperty(wp, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false);
					const float headroom = SDL_GetFloatProperty(wp, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f);
					const float sdrWhite = SDL_GetFloatProperty(wp, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 1.0f);
					sc->hdr.maxLuminance = headroom * sdrWhite * 80.0f;
					const bool wantPQ = d.hdr == HdrMode::HDR10;
					const SDL_GPUSwapchainComposition c = wantPQ ? SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084 : SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR;
					if ((d.hdr != HdrMode::Auto || sc->hdr.supported) && SDL_WindowSupportsGPUSwapchainComposition(gpu, window, c))
					{
						comp = c;
						sc->colorSpace = wantPQ ? ColorSpace::HDR10_PQ : ColorSpace::ScRGB_Linear;
					}
				}
				SDL_GPUPresentMode pm = SDL_GPU_PRESENTMODE_VSYNC;
				if (!d.vsync)
					pm = SDL_WindowSupportsGPUPresentMode(gpu, window, SDL_GPU_PRESENTMODE_MAILBOX) ? SDL_GPU_PRESENTMODE_MAILBOX
						: SDL_WindowSupportsGPUPresentMode(gpu, window, SDL_GPU_PRESENTMODE_IMMEDIATE) ? SDL_GPU_PRESENTMODE_IMMEDIATE : SDL_GPU_PRESENTMODE_VSYNC;
				if (!SDL_SetGPUSwapchainParameters(gpu, window, comp, pm)) { Fail("SDL_SetGPUSwapchainParameters"); return nullptr; }
				sc->back.sdlFormat = SDL_GetGPUSwapchainTextureFormat(gpu, window);
				sc->back.desc.format = FromSDL(sc->back.sdlFormat);
				swap = sc.get();
				return sc;
			}

			std::unique_ptr<Buffer> CreateBuffer(const BufferDesc& d) override
			{
				auto b = std::make_unique<SDLBuffer>();
				b->gpu = gpu;
				b->desc = d; b->desc.initialData = nullptr;
				if (d.usage & BufferUsage::Uniform)
				{
					b->cpu.assign(d.size, 0);
					if (d.initialData) std::memcpy(b->cpu.data(), d.initialData, d.size);
					return b;
				}
				SDL_GPUBufferCreateInfo bi{};
				bi.size = d.size;
				if (d.usage & BufferUsage::Vertex) bi.usage |= SDL_GPU_BUFFERUSAGE_VERTEX;
				if (d.usage & BufferUsage::Index) bi.usage |= SDL_GPU_BUFFERUSAGE_INDEX;
				if (d.usage & BufferUsage::Storage) bi.usage |= SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
				b->buffer = SDL_CreateGPUBuffer(gpu, &bi);
				if (!b->buffer) { Fail("SDL_CreateGPUBuffer"); return nullptr; }
				if (d.debugName) SDL_SetGPUBufferName(gpu, b->buffer, d.debugName);
				if (d.initialData) cmd.UpdateBuffer(b.get(), d.initialData, d.size, 0);
				return b;
			}

			std::unique_ptr<Texture> CreateTexture(const TextureDesc& d, std::span<const SubresourceData> initial) override
			{
				auto t = std::make_unique<SDLTexture>();
				t->gpu = gpu;
				t->desc = d;
				SDL_GPUTextureCreateInfo ti{};
				ti.type = d.type == TextureType::Cube ? SDL_GPU_TEXTURETYPE_CUBE : d.type == TextureType::Array2D ? SDL_GPU_TEXTURETYPE_2D_ARRAY : SDL_GPU_TEXTURETYPE_2D;
				const bool depth = d.usage & TextureUsage::DepthStencil;
				ti.format = t->sdlFormat = Actual(d.format, depth);
				if (d.usage & TextureUsage::Sampled) ti.usage |= SDL_GPU_TEXTUREUSAGE_SAMPLER;
				if (d.usage & TextureUsage::RenderTarget) ti.usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
				if (depth) ti.usage |= SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
				ti.width = d.width; ti.height = d.height;
				ti.layer_count_or_depth = d.type == TextureType::Cube ? 6 : std::max(1u, d.layers);
				ti.num_levels = std::max(1u, d.mipLevels);
				ti.sample_count = ToSamples(d.sampleCount);
				if (ti.format == SDL_GPU_TEXTUREFORMAT_INVALID) { lastError = "texture format not supported"; return nullptr; }
				if (d.sampleCount != 1 && (!(d.usage & (TextureUsage::RenderTarget | TextureUsage::DepthStencil)) ||
					!SupportsSampleCount(d.format, d.sampleCount))) { lastError = "texture sample count not supported"; return nullptr; }
				t->texture = SDL_CreateGPUTexture(gpu, &ti);
				if (!t->texture) { Fail("SDL_CreateGPUTexture"); return nullptr; }
				if (d.debugName) SDL_SetGPUTextureName(gpu, t->texture, d.debugName);
				size_t i = 0;
				for (uint32_t layer = 0; layer < ti.layer_count_or_depth && i < initial.size(); ++layer)
					for (uint32_t mip = 0; mip < ti.num_levels && i < initial.size(); ++mip, ++i)
						cmd.UpdateTexture(t.get(), mip, layer, initial[i], nullptr);
				return t;
			}

			std::unique_ptr<Sampler> CreateSampler(const SamplerDesc& d) override
			{
				SDL_GPUSamplerCreateInfo si{};
				const bool aniso = d.minFilter == Filter::Anisotropic || d.magFilter == Filter::Anisotropic;
				si.min_filter = d.minFilter == Filter::Point ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
				si.mag_filter = d.magFilter == Filter::Point ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
				si.mipmap_mode = d.mipFilter == Filter::Point ? SDL_GPU_SAMPLERMIPMAPMODE_NEAREST : SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
				si.address_mode_u = ToSDL(d.u); si.address_mode_v = ToSDL(d.v); si.address_mode_w = ToSDL(d.w);
				si.mip_lod_bias = d.mipLodBias;
				si.enable_anisotropy = aniso && d.maxAnisotropy > 1;
				si.max_anisotropy = float(std::max<uint8_t>(d.maxAnisotropy, 1));
				si.min_lod = 0; si.max_lod = d.maxLod;
				auto s = std::make_unique<SDLSampler>();
				s->gpu = gpu;
				s->sampler = SDL_CreateGPUSampler(gpu, &si);
				if (!s->sampler) { Fail("SDL_CreateGPUSampler"); return nullptr; }
				return s;
			}

			std::unique_ptr<Pipeline> CreatePipeline(const PipelineDesc& d) override
			{
				if (!d.vertexShader.code.empty() && d.pixelShader.samplers > kTextureSlots)
				{
					lastError = "pixel shader sampler count exceeds texture slot capacity";
					return nullptr;
				}
				SDL_GPUShader* vs = nullptr; SDL_GPUShader* ps = nullptr;
				std::vector<SDL_GPUShader*> temp;
				uint32_t samplers = 0;
				if (d.vertexShader.code.empty() && d.ffShadowReceiver)
				{
					// m2mp: sun shadow receivers (shaders/ff_uber.hlsl, FF_SHADOW)
					vs = PackShader(0, 0x100u | d.ffLayout);
					ps = PackShader(1, 32u + std::clamp<uint32_t>(d.ffStages, 1, 3));
					samplers = 4;
				}
				else if (d.vertexShader.code.empty())
				{
					vs = PackShader(0, d.ffLayout);
					ps = PackShader(1, d.ffPixelKey ? uint32_t(d.ffPixelKey) : std::clamp<uint32_t>(d.ffStages, 1, 3));
					samplers = d.ffPixelKey ? 1u : std::clamp<uint32_t>(d.ffStages, 1, 3);
				}
				else
				{
					auto make = [&](const ShaderBytecode& b, SDL_GPUShaderStage st) -> SDL_GPUShader*
					{
						SDL_GPUShaderCreateInfo si{};
						si.code = reinterpret_cast<const Uint8*>(b.code.data()); si.code_size = b.code.size();
						si.entrypoint = b.entry; si.format = sdlShaderFormat; si.stage = st;
						si.num_samplers = b.samplers; si.num_uniform_buffers = b.uniformBuffers;
						si.num_storage_buffers = b.storageBuffers; si.num_storage_textures = b.storageTextures;
						SDL_GPUShader* s = SDL_CreateGPUShader(gpu, &si);
						if (s) temp.push_back(s); else Fail("SDL_CreateGPUShader");
						return s;
					};
					vs = make(d.vertexShader, SDL_GPU_SHADERSTAGE_VERTEX);
					ps = make(d.pixelShader, SDL_GPU_SHADERSTAGE_FRAGMENT);
					samplers = d.pixelShader.samplers;
				}
				if (!vs || !ps) { for (auto* s : temp) SDL_ReleaseGPUShader(gpu, s); return nullptr; }

				SDL_GPUVertexAttribute attrs[8]{};
				uint32_t na = 0;
				for (const VertexAttribute& a : d.layout.attributes)
				{
					if (na == 8) break;
					attrs[na++] = { Location(a.semantic), a.slot, ToSDL(a.format), a.offset };
				}
				SDL_GPUVertexBufferDescription vbd[4]{};
				uint32_t nvb = 0;
				for (uint32_t s = 0; s < 4; ++s)
					if (d.layout.strides[s]) vbd[nvb++] = { s, d.layout.strides[s], SDL_GPU_VERTEXINPUTRATE_VERTEX, 0 };

				SDL_GPUColorTargetDescription ct{};
				ct.format = d.colorFormat == Format::Unknown ? SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM : ToSDL(d.colorFormat);
				auto& bs = ct.blend_state;
				bs.enable_blend = d.blend.enable;
				bs.src_color_blendfactor = ToSDL(d.blend.src); bs.dst_color_blendfactor = ToSDL(d.blend.dst); bs.color_blend_op = ToSDL(d.blend.op);
				bs.src_alpha_blendfactor = ToSDL(d.blend.srcAlpha); bs.dst_alpha_blendfactor = ToSDL(d.blend.dstAlpha); bs.alpha_blend_op = ToSDL(d.blend.opAlpha);
				bs.enable_color_write_mask = true;
				bs.color_write_mask = d.blend.writeMask & 0xF;

				SDL_GPUGraphicsPipelineCreateInfo pi{};
				pi.vertex_shader = vs; pi.fragment_shader = ps;
				pi.vertex_input_state = { vbd, nvb, attrs, na };
				pi.primitive_type = ToSDL(d.topology);
				pi.rasterizer_state.fill_mode = d.raster.fill == FillMode::Wireframe ? SDL_GPU_FILLMODE_LINE : SDL_GPU_FILLMODE_FILL;
				pi.rasterizer_state.cull_mode = SDL_GPUCullMode(int(d.raster.cull));
				pi.rasterizer_state.front_face = d.raster.frontCounterClockwise ? SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE : SDL_GPU_FRONTFACE_CLOCKWISE;
				pi.rasterizer_state.enable_depth_bias = d.raster.depthBias != 0 || d.raster.slopeScaledDepthBias != 0;
				pi.rasterizer_state.depth_bias_constant_factor = float(d.raster.depthBias);
				pi.rasterizer_state.depth_bias_slope_factor = d.raster.slopeScaledDepthBias;
				pi.rasterizer_state.enable_depth_clip = true;
				pi.multisample_state.sample_count = ToSamples(d.sampleCount);
				const bool hasDepth = d.depthFormat != Format::Unknown;
				auto& ds = pi.depth_stencil_state;
				ds.enable_depth_test = hasDepth && d.depthStencil.depthTest;
				ds.enable_depth_write = hasDepth && d.depthStencil.depthWrite;
				ds.compare_op = ToSDL(d.depthStencil.depthFunc);
				ds.enable_stencil_test = hasDepth && d.depthStencil.stencil;
				ds.front_stencil_state = { ToSDL(d.depthStencil.stencilFail), ToSDL(d.depthStencil.stencilPass), ToSDL(d.depthStencil.stencilDepthFail), ToSDL(d.depthStencil.stencilFunc) };
				ds.back_stencil_state = ds.front_stencil_state;
				ds.compare_mask = d.depthStencil.stencilRead; ds.write_mask = d.depthStencil.stencilWrite;
				pi.target_info.color_target_descriptions = &ct;
				pi.target_info.num_color_targets = 1;
				pi.target_info.has_depth_stencil_target = hasDepth;
				pi.target_info.depth_stencil_format = hasDepth ? Actual(d.depthFormat, true) : SDL_GPU_TEXTUREFORMAT_INVALID;

				auto p = std::make_unique<SDLPipeline>();
				p->gpu = gpu;
				p->pipeline = SDL_CreateGPUGraphicsPipeline(gpu, &pi);
				for (auto* s : temp) SDL_ReleaseGPUShader(gpu, s);
				if (!p->pipeline) { Fail("SDL_CreateGPUGraphicsPipeline"); return nullptr; }
				p->numSamplers = samplers;
				p->scissor = d.raster.scissor;
				p->hash = uint64_t(d.ffLayout) << 56 ^ uint64_t(d.ffStages) << 48 ^ uint64_t(reinterpret_cast<uintptr_t>(p->pipeline));
				return p;
			}

			void SetGpuTiming(bool on) override { gpuTiming = on; gpuTimeSum = 0.0; gpuTimeFrames = 0; }
			float GpuFrameMs() override
			{
				if (!gpuTiming || !gpuTimeFrames) return -1.0f;
				const float ms = float(gpuTimeSum / gpuTimeFrames);
				gpuTimeSum = 0.0; gpuTimeFrames = 0;
				return ms;
			}

			CommandList& BeginFrame() override
			{
				cb = SDL_AcquireGPUCommandBuffer(gpu);
				if (swap)
				{
					SDL_GPUTexture* tex = nullptr; Uint32 w = 0, h = 0;
					if (!cb || !SDL_WaitAndAcquireGPUSwapchainTexture(cb, swap->window, &tex, &w, &h)) tex = nullptr;
					swap->back.texture = tex;
					swap->back.desc.width = w; swap->back.desc.height = h;
				}
				cmd.ringOffset.clear();
				return cmd;
			}

			void EndFrame() override
			{
				if (cmd.inPass) cmd.EndRenderPass();
				if (!cb) cb = SDL_AcquireGPUCommandBuffer(gpu);
				cmd.Flush(true);     // uploads issued outside a pass
				if (cb && gpuTiming)
				{
					// the previous frame was waited for: the GPU starts with this one
					const Uint64 t0 = SDL_GetTicksNS();
					SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
					if (fence && SDL_WaitForGPUFences(gpu, true, &fence, 1))
					{
						gpuTimeSum += double(SDL_GetTicksNS() - t0) * 1e-6;
						++gpuTimeFrames;
					}
					if (fence) SDL_ReleaseGPUFence(gpu, fence);
				}
				else if (cb) SDL_SubmitGPUCommandBuffer(cb);
				cb = nullptr;
				if (swap) { swap->presentedLast = swap->back.texture != nullptr; swap->back.texture = nullptr; }
				ResetTransfer();
				++frameSerial;
			}

			// ----- upload staging
			bool Stage(const void* data, uint32_t size, uint32_t& chunk, uint32_t& offset)
			{
				const uint32_t aligned = (chunkUsed + 15u) & ~15u;
				if (chunks.empty() || aligned + size > chunkSize.back())
				{
					const uint32_t sz = std::max(kTransferChunk, (size + 0xFFFFu) & ~0xFFFFu);
					SDL_GPUTransferBufferCreateInfo ti{ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, sz, 0 };
					SDL_GPUTransferBuffer* t = SDL_CreateGPUTransferBuffer(gpu, &ti);
					if (!t) return Fail("SDL_CreateGPUTransferBuffer");
					chunks.push_back(t); chunkSize.push_back(sz); chunkUsed = 0;
					if (chunks.size() == 1) chunkFresh = false; // brand new: nothing to cycle
				}
				else chunkUsed = aligned;
				chunk = uint32_t(chunks.size() - 1);
				offset = chunkUsed;
				const bool cycle = chunk == 0 && chunkFresh;
				uint8_t* p = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(gpu, chunks[chunk], cycle));
				if (!p) return Fail("SDL_MapGPUTransferBuffer");
				if (cycle) chunkFresh = false;
				std::memcpy(p + offset, data, size);
				SDL_UnmapGPUTransferBuffer(gpu, chunks[chunk]);
				chunkUsed = offset + size;
				return true;
			}

			void ResetTransfer()
			{
				// keep the first chunk (cycled on its next use), drop the extra ones
				for (size_t i = 1; i < chunks.size(); ++i) SDL_ReleaseGPUTransferBuffer(gpu, chunks[i]);
				if (chunks.size() > 1) { chunks.resize(1); chunkSize.resize(1); }
				chunkUsed = 0;
				chunkFresh = true;
			}

			bool ReadTexture(Texture* texture, std::vector<uint8_t>& rgba) override
			{
				rgba.clear();
				auto* t = static_cast<SDLTexture*>(texture);
				if (!t || !t->texture) return false;
				const Format f = t->desc.format;
				if (f != Format::RGBA8_UNorm && f != Format::BGRA8_UNorm && f != Format::RGBA8_UNorm_sRGB && f != Format::BGRA8_UNorm_sRGB) return false;
				const uint32_t w = t->desc.width, h = t->desc.height, size = w * h * 4;
				SDL_GPUTransferBufferCreateInfo ti{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, size, 0 };
				SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(gpu, &ti);
				SDL_GPUCommandBuffer* c = tb ? SDL_AcquireGPUCommandBuffer(gpu) : nullptr;
				if (!c) { if (tb) SDL_ReleaseGPUTransferBuffer(gpu, tb); return Fail("readback"); }
				SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(c);
				SDL_GPUTextureRegion src{}; src.texture = t->texture; src.w = w; src.h = h; src.d = 1;
				SDL_GPUTextureTransferInfo dst{ tb, 0, w, h };
				SDL_DownloadFromGPUTexture(cp, &src, &dst);
				SDL_EndGPUCopyPass(cp);
				SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(c);
				bool ok = fence && SDL_WaitForGPUFences(gpu, true, &fence, 1);
				if (fence) SDL_ReleaseGPUFence(gpu, fence);
				if (ok)
				{
					const uint8_t* p = static_cast<const uint8_t*>(SDL_MapGPUTransferBuffer(gpu, tb, false));
					ok = p != nullptr;
					if (ok)
					{
						rgba.assign(p, p + size);
						if (f == Format::BGRA8_UNorm || f == Format::BGRA8_UNorm_sRGB)
							for (uint32_t i = 0; i < size; i += 4) std::swap(rgba[i], rgba[i + 2]);
						SDL_UnmapGPUTransferBuffer(gpu, tb);
					}
				}
				SDL_ReleaseGPUTransferBuffer(gpu, tb);
				return ok;
			}
		};

		SDLSwapchain::~SDLSwapchain()
		{
			if (dev && dev->gpu)
			{
				SDL_WaitForGPUIdle(dev->gpu);
				SDL_ReleaseWindowFromGPUDevice(dev->gpu, window);
				if (dev->swap == this) dev->swap = nullptr;
			}
		}

		void SDLSwapchain::SetVsync(bool on)
		{
			desc.vsync = on;
			SDL_GPUPresentMode pm = SDL_GPU_PRESENTMODE_VSYNC;
			if (!on) pm = SDL_WindowSupportsGPUPresentMode(dev->gpu, window, SDL_GPU_PRESENTMODE_MAILBOX) ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_IMMEDIATE;
			const SDL_GPUSwapchainComposition comp = colorSpace == ColorSpace::HDR10_PQ ? SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084
				: colorSpace == ColorSpace::ScRGB_Linear ? SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR : SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
			SDL_SetGPUSwapchainParameters(dev->gpu, window, comp, pm);
		}

		// ---------------------------------------------------------- command list implementation

		void SDLCommandList::BeginRenderPass(const RenderPassDesc& p)
		{
			if (inPass) EndRenderPass();
			pass = p;
			inPass = true;
			++passSerial;
			cmds.clear();
			uniformArena.clear();
			std::fill(std::begin(curUniforms), std::end(curUniforms), Cmd{ Cmd::Uniforms });
			std::fill(std::begin(curVB), std::end(curVB), nullptr); curIB = nullptr;
			std::fill(std::begin(curTex), std::end(curTex), nullptr);
			// default viewport = first target, like D3D11 OMSetRenderTargets + RSSetViewports
			Texture* t0 = p.color[0].target ? p.color[0].target : (dev->swap ? &dev->swap->back : nullptr);
			if (t0) SetViewport({ 0, 0, float(t0->Desc().width), float(t0->Desc().height), 0, 1 });
		}

		void SDLCommandList::EndRenderPass()
		{
			if (!inPass) return;
			Flush(true);
			inPass = false;
		}

		void SDLCommandList::SetUniforms(BindGroup g, Buffer* b, uint32_t offset, uint32_t size)
		{
			auto* buf = static_cast<SDLBuffer*>(b);
			if (!buf || buf->cpu.empty()) return;
			const auto cap = buf->cpu.size();
			if (size > cap || offset > cap - size)
			{
				dev->lastError = "uniform buffer binding out of range";
				return;
			}
			if (size == 0) size = uint32_t(cap - offset);
			Cmd c{ Cmd::Uniforms, buf };
			c.a = UniformSlot(g); c.b = offset; c.c = size;
			curUniforms[c.a] = c;
		}

		bool SDLCommandList::StageCopy(const void* data, uint32_t size, Copy& c)
		{
			return dev->Stage(data, size, c.chunk, c.srcOffset);
		}

		uint32_t SDLCommandList::UploadDynamic(Buffer* ring, const void* data, uint32_t size)
		{
			auto* b = static_cast<SDLBuffer*>(ring);
			if (!b || !b->buffer) return UINT32_MAX;
			uint32_t& at = ringOffset[ring];
			const uint32_t start = (at + 15u) & ~15u;
			if (start + size > b->desc.size) return UINT32_MAX; // ring full for this frame
			Copy c{ Copy::ToBuffer };
			if (!StageCopy(data, size, c)) return UINT32_MAX;
			c.buffer = b->buffer; c.dstOffset = start; c.size = size;
			c.cycle = b->cycledInFrame != dev->frameSerial; // first write this frame: fresh buffer
			b->cycledInFrame = dev->frameSerial;
			copies.push_back(c);
			at = start + size;
			return start;
		}

		void SDLCommandList::UpdateBuffer(Buffer* buf, const void* data, uint32_t size, uint32_t offset)
		{
			auto* b = static_cast<SDLBuffer*>(buf);
			if (!b) return;
			if (!b->cpu.empty())
			{
				const auto cap = b->cpu.size();
				if (size > cap || offset > cap - size)
				{
					dev->lastError = "uniform buffer update out of range";
					return;
				}
				std::memcpy(b->cpu.data() + offset, data, size);
				return;
			}
			if (inPass && b->usedInPass == passSerial) Flush(false); // a recorded draw still needs the old data
			Copy c{ Copy::ToBuffer };
			if (!StageCopy(data, size, c)) return;
			c.buffer = b->buffer; c.dstOffset = offset; c.size = size;
			c.cycle = false;
			copies.push_back(c);
		}

		void SDLCommandList::UpdateTexture(Texture* tex, uint32_t mip, uint32_t layer, const SubresourceData& d, const Rect* r)
		{
			auto* t = static_cast<SDLTexture*>(tex);
			if (!t || !t->texture || !d.data) return;
			if (inPass && t->usedInPass == passSerial) Flush(false);
			const uint32_t mw = std::max(1u, t->desc.width >> mip), mh = std::max(1u, t->desc.height >> mip);
			const uint32_t x = r ? uint32_t(r->left) : 0, y = r ? uint32_t(r->top) : 0;
			const uint32_t w = r ? uint32_t(r->right - r->left) : mw, h = r ? uint32_t(r->bottom - r->top) : mh;
			const bool bc = IsBC(t->desc.format);
			const uint32_t blockBytes = SDL_GPUTextureFormatTexelBlockSize(t->sdlFormat);
			const uint32_t rows = bc ? (h + 3) / 4 : h;
			const uint32_t pitch = d.rowPitch ? d.rowPitch : (bc ? (w + 3) / 4 * blockBytes : w * blockBytes);
			Copy c{ Copy::ToTexture };
			if (!StageCopy(d.data, pitch * rows, c)) return;
			c.texture = t->texture; c.mip = mip; c.layer = layer; c.x = x; c.y = y; c.w = w; c.h = h;
			c.pixelsPerRow = bc ? pitch / blockBytes * 4 : pitch / blockBytes;
			copies.push_back(c);
		}

		void SDLCommandList::MarkUsed()
		{
			// Snapshot bound uniforms for this draw, after any intervening updates.
			for (const Cmd& u : curUniforms)
				if (u.ptr && u.c)
				{
					const auto& cpu = static_cast<SDLBuffer*>(u.ptr)->cpu;
					Cmd c = u;
					c.b = uint32_t(uniformArena.size());
					uniformArena.insert(uniformArena.end(), cpu.begin() + u.b, cpu.begin() + u.b + u.c);
					Rec(c);
				}
			for (Buffer* b : curVB) if (b) static_cast<SDLBuffer*>(b)->usedInPass = passSerial;
			if (curIB) static_cast<SDLBuffer*>(curIB)->usedInPass = passSerial;
			for (Texture* t : curTex) if (t) static_cast<SDLTexture*>(t)->usedInPass = passSerial;
		}

		void SDLCommandList::Draw(uint32_t vc, uint32_t fv, uint32_t ic, uint32_t fi)
		{
			MarkUsed();
			Cmd c{ Cmd::Draw_ }; c.a = vc; c.b = fv; c.c = ic; c.d = fi; Rec(c);
		}

		void SDLCommandList::DrawIndexed(uint32_t ic, uint32_t fi, int32_t bv, uint32_t inst, uint32_t finst)
		{
			MarkUsed();
			Cmd c{ Cmd::DrawIndexed_ }; c.a = ic; c.b = fi; c.e = bv; c.c = inst; c.d = finst; Rec(c);
		}

		void SDLCommandList::Flush(bool endOfPass)
		{
			SDL_GPUCommandBuffer* cb = dev->cb;
			if (!cb) { if (inPass) cmds.clear(); return; } // copies wait for the next command buffer

			if (!copies.empty())
			{
				SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cb);
				for (const Copy& c : copies)
				{
					if (c.type == Copy::ToBuffer)
					{
						SDL_GPUTransferBufferLocation src{ dev->chunks[c.chunk], c.srcOffset };
						SDL_GPUBufferRegion dst{ c.buffer, c.dstOffset, c.size };
						SDL_UploadToGPUBuffer(cp, &src, &dst, c.cycle);
					}
					else
					{
						SDL_GPUTextureTransferInfo src{ dev->chunks[c.chunk], c.srcOffset, c.pixelsPerRow, 0 };
						SDL_GPUTextureRegion dst{}; dst.texture = c.texture; dst.mip_level = c.mip; dst.layer = c.layer;
						dst.x = c.x; dst.y = c.y; dst.w = c.w; dst.h = c.h; dst.d = 1;
						SDL_UploadToGPUTexture(cp, &src, &dst, false);
					}
				}
				SDL_EndGPUCopyPass(cp);
				copies.clear();
			}

			if (!inPass) return;

			// ----- render pass
			SDL_GPUColorTargetInfo ct[4]{};
			uint32_t nct = 0;
			bool skip = false;
			SDL_Rect fullRect{}; // viewport/scissor of a fresh SDL pass: the whole first target
			for (uint8_t i = 0; i < pass.colorCount && i < 4; ++i)
			{
				Texture* t = pass.color[i].target ? pass.color[i].target : (i == 0 && dev->swap ? &dev->swap->back : nullptr);
				SDL_GPUTexture* tex = t ? static_cast<SDLTexture*>(t)->texture : nullptr;
				if (!tex) { if (i == 0) skip = true; continue; }
				if (i == 0) fullRect = { 0, 0, int(t->Desc().width), int(t->Desc().height) };
				SDL_GPUColorTargetInfo& c = ct[nct++];
				c.texture = tex;
				c.clear_color = { pass.color[i].clear.r, pass.color[i].clear.g, pass.color[i].clear.b, pass.color[i].clear.a };
				c.load_op = pass.color[i].load == LoadOp::Clear ? SDL_GPU_LOADOP_CLEAR : pass.color[i].load == LoadOp::Load ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_DONT_CARE;
				c.store_op = pass.color[i].store == StoreOp::Store ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
				if (pass.color[i].resolveTarget)
				{
					c.resolve_texture = static_cast<SDLTexture*>(pass.color[i].resolveTarget)->texture;
					c.store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
				}
			}
			SDL_GPUDepthStencilTargetInfo dt{};
			const bool depth = pass.hasDepth && pass.depth.target;
			if (depth)
			{
				dt.texture = static_cast<SDLTexture*>(pass.depth.target)->texture;
				dt.clear_depth = pass.depth.clearDepth; dt.clear_stencil = pass.depth.clearStencil;
				dt.load_op = dt.stencil_load_op = pass.depth.load == LoadOp::Clear ? SDL_GPU_LOADOP_CLEAR : pass.depth.load == LoadOp::Load ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_DONT_CARE;
				dt.store_op = dt.stencil_store_op = (pass.depth.store == StoreOp::Store || !endOfPass) ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
			}
			// Internal upload flushes keep the multisample data; the final pass resolves it.
			if (!endOfPass) for (uint32_t i = 0; i < nct; ++i) ct[i].store_op = SDL_GPU_STOREOP_STORE;

			if (!skip)
			{
				SDL_GPURenderPass* rp = SDL_BeginGPURenderPass(cb, ct, nct, depth ? &dt : nullptr);
				SDLPipeline* pipe = nullptr;
				SDL_GPUBufferBinding vb[4]{}; bool vbDirty = false;
				SDL_GPUTextureSamplerBinding ts[kTextureSlots]{};
				for (auto& b : ts) { b.texture = dev->white.texture; b.sampler = dev->defaultSampler.sampler; }
				bool tsDirty = true;
				SDL_Rect viewport = fullRect, scissor{};
				bool haveScissor = false;
				for (const Cmd& c : cmds)
				{
					switch (c.type)
					{
					case Cmd::Pipeline_:
						pipe = static_cast<SDLPipeline*>(c.ptr);
						if (pipe) { SDL_BindGPUGraphicsPipeline(rp, pipe->pipeline); tsDirty = true; }
						break;
					case Cmd::Viewport_: { SDL_GPUViewport v{ c.f[0], c.f[1], c.f[2], c.f[3], c.f[4], c.f[5] }; SDL_SetGPUViewport(rp, &v); viewport = { int(v.x), int(v.y), int(v.w), int(v.h) }; break; }
					case Cmd::Scissor_: scissor = { int(c.a), int(c.b), int(c.c), int(c.d) }; haveScissor = true; break;
					case Cmd::BlendFactor_: SDL_SetGPUBlendConstants(rp, { c.f[0], c.f[1], c.f[2], c.f[3] }); break;
					case Cmd::StencilRef_: SDL_SetGPUStencilReference(rp, Uint8(c.a)); break;
					case Cmd::VB:
						if (c.a < 4) { vb[c.a] = { c.ptr ? static_cast<SDLBuffer*>(c.ptr)->buffer : nullptr, c.b }; vbDirty = true; }
						break;
					case Cmd::IB:
						if (c.ptr)
						{
							SDL_GPUBufferBinding ib{ static_cast<SDLBuffer*>(c.ptr)->buffer, c.b };
							SDL_BindGPUIndexBuffer(rp, &ib, c.a == uint32_t(IndexType::UInt16) ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT);
						}
						break;
					case Cmd::Uniforms:
						SDL_PushGPUVertexUniformData(cb, c.a, uniformArena.data() + c.b, c.c);
						SDL_PushGPUFragmentUniformData(cb, c.a, uniformArena.data() + c.b, c.c);
						break;
					case Cmd::Tex:
						if (c.a < kTextureSlots)
						{
							auto* t = static_cast<SDLTexture*>(c.ptr);
							ts[c.a].texture = t && t->texture ? t->texture : dev->white.texture;
							tsDirty = true;
						}
						break;
					case Cmd::Smp:
						if (c.a < kTextureSlots)
						{
							auto* s = static_cast<SDLSampler*>(c.ptr);
							ts[c.a].sampler = s ? s->sampler : dev->defaultSampler.sampler;
							tsDirty = true;
						}
						break;
					case Cmd::Draw_:
					case Cmd::DrawIndexed_:
						if (!pipe) break;
						SDL_SetGPUScissor(rp, pipe->scissor && haveScissor ? &scissor : &viewport);
						if (vbDirty)
						{
							for (uint32_t i = 0; i < std::size(vb); ++i)
								if (vb[i].buffer) SDL_BindGPUVertexBuffers(rp, i, &vb[i], 1);
							vbDirty = false;
						}
						if (tsDirty && pipe->numSamplers) { SDL_BindGPUFragmentSamplers(rp, 0, ts, pipe->numSamplers); tsDirty = false; }
						if (c.type == Cmd::Draw_) SDL_DrawGPUPrimitives(rp, c.a, c.c, c.b, c.d);
						else SDL_DrawGPUIndexedPrimitives(rp, c.a, c.c, c.b, c.e, c.d);
						break;
					}
				}
				SDL_EndGPURenderPass(rp);
			}

			// keep the bindings for the continuation of a split pass
			if (!endOfPass)
			{
				std::vector<Cmd> keep;
				Cmd last[16]{}; bool have[16]{};
				Cmd vbs[4]{}; bool haveVB[4]{};
				Cmd texs[kTextureSlots]{}, smps[kTextureSlots]{}; bool haveT[kTextureSlots]{}, haveS[kTextureSlots]{};
				Cmd unis[kUniformSlots]{}; bool haveU[kUniformSlots]{};
				std::vector<uint8_t> arena;
				for (const Cmd& c : cmds)
				{
					if (c.type == Cmd::VB && c.a < 4) { vbs[c.a] = c; haveVB[c.a] = true; }
					else if (c.type == Cmd::Tex && c.a < kTextureSlots) { texs[c.a] = c; haveT[c.a] = true; }
					else if (c.type == Cmd::Smp && c.a < kTextureSlots) { smps[c.a] = c; haveS[c.a] = true; }
					else if (c.type == Cmd::Uniforms && c.a < kUniformSlots) { unis[c.a] = c; haveU[c.a] = true; }
					else if (c.type != Cmd::Draw_ && c.type != Cmd::DrawIndexed_) { last[c.type] = c; have[c.type] = true; }
				}
				for (int i = 0; i < 16; ++i) if (have[i]) keep.push_back(last[i]);
				for (int i = 0; i < 4; ++i) if (haveVB[i]) keep.push_back(vbs[i]);
				for (uint32_t i = 0; i < kTextureSlots; ++i) { if (haveT[i]) keep.push_back(texs[i]); if (haveS[i]) keep.push_back(smps[i]); }
				for (uint32_t i = 0; i < kUniformSlots; ++i)
					if (haveU[i])
					{
						Cmd u = unis[i];
						const uint32_t at = uint32_t(arena.size());
						arena.insert(arena.end(), uniformArena.begin() + u.b, uniformArena.begin() + u.b + u.c);
						u.b = at; keep.push_back(u);
					}
				cmds.swap(keep);
				uniformArena.swap(arena);
				for (uint8_t i = 0; i < 4; ++i) { pass.color[i].load = LoadOp::Load; }
				pass.depth.load = LoadOp::Load;
				++passSerial;
			}
			else
			{
				cmds.clear();
				uniformArena.clear();
			}
		}
	}

	std::unique_ptr<Device> CreateSDLGPUDevice(const DeviceDesc& desc, std::string* error)
	{
		auto fail = [&](const std::string& e) -> std::unique_ptr<Device> { if (error) *error = e; return nullptr; };
		if (!SDL_WasInit(SDL_INIT_VIDEO) && !SDL_InitSubSystem(SDL_INIT_VIDEO)) return fail(std::string("SDL_Init: ") + SDL_GetError());

		const char* driver = desc.api == Api::D3D12 ? "direct3d12" : desc.api == Api::Vulkan ? "vulkan" : desc.api == Api::Metal ? "metal" : nullptr;
		auto dev = std::make_unique<SDLDevice>();
		dev->gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL, desc.debug, driver);
		if (!dev->gpu) return fail(std::string("SDL_CreateGPUDevice: ") + SDL_GetError());
		dev->cmd.dev = dev.get();

		const SDL_GPUShaderFormat fm = SDL_GetGPUShaderFormats(dev->gpu);
		if (fm & SDL_GPU_SHADERFORMAT_DXIL) { dev->packFormat = ShaderFormat::DXIL; dev->sdlShaderFormat = SDL_GPU_SHADERFORMAT_DXIL; }
		else if (fm & SDL_GPU_SHADERFORMAT_SPIRV) { dev->packFormat = ShaderFormat::SPIRV; dev->sdlShaderFormat = SDL_GPU_SHADERFORMAT_SPIRV; }
		else if (fm & SDL_GPU_SHADERFORMAT_MSL) { dev->packFormat = ShaderFormat::MSL; dev->sdlShaderFormat = SDL_GPU_SHADERFORMAT_MSL; }
		else return fail("no supported shader format");
		if (!dev->LoadPack(desc.shaderPack)) return fail(dev->lastError);

		DeviceCaps& c = dev->caps;
		c.apiName = SDL_GetGPUDeviceDriver(dev->gpu);
		c.adapterName = "SDL3 GPU (" + c.apiName + ")";
		c.featureLevel = FeatureLevel::Level_11_1;
		c.maxTextureSize = 8192;
		c.instancing = true;
		c.computeShaders = true;
		c.depthTextureSampling = true;
		c.samplerBorder = false;
		c.bcTextures = SDL_GPUTextureSupportsFormat(dev->gpu, SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER);
		dev->d24s8 = SDL_GPUTextureSupportsFormat(dev->gpu, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);

		// 1x1 white texture for unbound stages (D3D9 reads white there) and a default sampler
		TextureDesc wd; wd.format = Format::RGBA8_UNorm; wd.width = wd.height = 1;
		const uint32_t px = 0xFFFFFFFFu;
		const SubresourceData sd{ &px, 4, 4 };
		auto w = dev->CreateTexture(wd, std::span<const SubresourceData>(&sd, 1));
		auto s = dev->CreateSampler(SamplerDesc{});
		if (!w || !s) return fail(dev->lastError);
		auto* wt = static_cast<SDLTexture*>(w.get());
		dev->white.texture = wt->texture; dev->white.sdlFormat = wt->sdlFormat; dev->white.desc = wt->desc;
		wt->texture = nullptr;   // ownership moves to dev->white
		dev->defaultSampler.sampler = static_cast<SDLSampler*>(s.get())->sampler;
		static_cast<SDLSampler*>(s.get())->sampler = nullptr;
		return dev;
	}
}
