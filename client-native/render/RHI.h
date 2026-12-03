// SPDX-License-Identifier: MIT
// RHI.h - backend-neutral render hardware interface.
// Plain C++20, no platform headers. Backends: D3D11, SDL3 GPU, GLES3 (WebGL2),
// later WebGPU.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace rhi
{
	// ------------------------------------------------------------ basics

	enum class Backend : uint8_t { D3D11, SDL3GPU, WebGPU, GLES3 };

	// Lowest common feature tiers. D3D11 maps 1:1; other backends report the
	// closest tier. The low-end profile runs on Level_10_0/9_3.
	enum class FeatureLevel : uint8_t { Level_9_3, Level_10_0, Level_10_1, Level_11_0, Level_11_1 };

	enum class Format : uint8_t
	{
		Unknown,
		RGBA8_UNorm, RGBA8_UNorm_sRGB, BGRA8_UNorm, BGRA8_UNorm_sRGB,
		B5G6R5_UNorm, B5G5R5A1_UNorm, B4G4R4A4_UNorm, // 16-bit "Sparmodus" formats
		RGB10A2_UNorm, RGBA16_Float, R8_UNorm, R16_Float, R32_Float,
		BC1_UNorm, BC2_UNorm, BC3_UNorm,               // DXT1/3/5
		D16_UNorm, D24_UNorm_S8_UInt, D32_Float,
	};

	enum class ColorSpace : uint8_t { SRGB, ScRGB_Linear, HDR10_PQ };

	struct Color { float r = 0, g = 0, b = 0, a = 1; };
	struct Viewport { float x = 0, y = 0, width = 0, height = 0, minDepth = 0, maxDepth = 1; };
	struct Rect { int32_t left = 0, top = 0, right = 0, bottom = 0; };

	// ------------------------------------------------------------ resources

	enum class BufferUsage : uint8_t { Vertex = 1, Index = 2, Uniform = 4, Storage = 8 };
	constexpr BufferUsage operator|(BufferUsage a, BufferUsage b) { return BufferUsage(uint8_t(a) | uint8_t(b)); }
	constexpr bool operator&(BufferUsage a, BufferUsage b) { return (uint8_t(a) & uint8_t(b)) != 0; }

	// Static: uploaded once. Dynamic: rewritten per frame through the upload
	// ring (replaces Lock(D3DLOCK_DISCARD/NOOVERWRITE)).
	enum class MemoryUsage : uint8_t { Static, Dynamic };
	enum class IndexType : uint8_t { UInt16, UInt32 };

	struct BufferDesc
	{
		uint32_t size = 0;
		BufferUsage usage = BufferUsage::Vertex;
		MemoryUsage memory = MemoryUsage::Static;
		uint32_t stride = 0; // structured/storage buffers
		const void* initialData = nullptr;
		const char* debugName = nullptr;
	};

	enum class TextureType : uint8_t { Tex2D, Cube, Array2D };
	enum class TextureUsage : uint8_t { Sampled = 1, RenderTarget = 2, DepthStencil = 4 };
	constexpr TextureUsage operator|(TextureUsage a, TextureUsage b) { return TextureUsage(uint8_t(a) | uint8_t(b)); }
	constexpr bool operator&(TextureUsage a, TextureUsage b) { return (uint8_t(a) & uint8_t(b)) != 0; }

	struct TextureDesc
	{
		TextureType type = TextureType::Tex2D;
		Format format = Format::RGBA8_UNorm;
		TextureUsage usage = TextureUsage::Sampled;
		uint32_t width = 1, height = 1, layers = 1, mipLevels = 1;
		uint8_t sampleCount = 1;
		const char* debugName = nullptr;
	};

	struct SubresourceData { const void* data = nullptr; uint32_t rowPitch = 0; uint32_t slicePitch = 0; };

	enum class Filter : uint8_t { Point, Linear, Anisotropic };
	enum class AddressMode : uint8_t { Wrap, Mirror, Clamp, Border };

	struct SamplerDesc
	{
		Filter minFilter = Filter::Linear, magFilter = Filter::Linear, mipFilter = Filter::Linear;
		AddressMode u = AddressMode::Wrap, v = AddressMode::Wrap, w = AddressMode::Wrap;
		uint8_t maxAnisotropy = 1;
		float mipLodBias = 0.0f;
		float maxLod = 1000.0f;   // 0 = D3D9 MIPFILTER NONE (top level only)
		Color border{};
	};

	// ------------------------------------------------------------ pipeline state

	enum class Blend : uint8_t { Zero, One, SrcColor, InvSrcColor, SrcAlpha, InvSrcAlpha, DestAlpha, InvDestAlpha, DestColor, InvDestColor, BlendFactor, InvBlendFactor };
	enum class BlendOp : uint8_t { Add, Subtract, RevSubtract, Min, Max };
	enum class CompareFunc : uint8_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };
	enum class CullMode : uint8_t { None, Front, Back };
	enum class FillMode : uint8_t { Solid, Wireframe };
	enum class StencilOp : uint8_t { Keep, Zero, Replace, IncrSat, DecrSat, Invert, Incr, Decr };
	enum class PrimitiveTopology : uint8_t { PointList, LineList, LineStrip, TriangleList, TriangleStrip };

	struct BlendState
	{
		bool enable = false;
		Blend src = Blend::One, dst = Blend::Zero; BlendOp op = BlendOp::Add;
		Blend srcAlpha = Blend::One, dstAlpha = Blend::Zero; BlendOp opAlpha = BlendOp::Add;
		uint8_t writeMask = 0xF; // RGBA
	};

	struct DepthStencilState
	{
		bool depthTest = true, depthWrite = true;
		CompareFunc depthFunc = CompareFunc::LessEqual;
		bool stencil = false;
		uint8_t stencilRead = 0xFF, stencilWrite = 0xFF;
		CompareFunc stencilFunc = CompareFunc::Always;
		StencilOp stencilFail = StencilOp::Keep, stencilDepthFail = StencilOp::Keep, stencilPass = StencilOp::Keep;
	};

	struct RasterState
	{
		CullMode cull = CullMode::Back; // DX9 default D3DCULL_CCW = cull back with clockwise front faces
		bool frontCounterClockwise = false;
		FillMode fill = FillMode::Solid;
		int32_t depthBias = 0; float slopeScaledDepthBias = 0.0f;
		bool scissor = false;
	};

	// Fixed-function state that the uber-shader evaluates.
	// It is part of the pipeline key (shader permutation) or of the per-draw constants.
	enum class TexOp : uint8_t { Disable, SelectArg1, SelectArg2, Modulate, Modulate2X, Modulate4X, Add, AddSigned, Subtract, BlendTextureAlpha, BlendDiffuseAlpha, BlendCurrentAlpha };
	enum class TexArg : uint8_t { Texture, Diffuse, Current, TFactor, Specular };
	enum class TexCoordGen : uint8_t { PassThru, CameraSpacePosition, CameraSpaceNormal, CameraSpaceReflection };
	enum class FogMode : uint8_t { None, Linear, Exp, Exp2 };

	struct TextureStage
	{
		TexOp colorOp = TexOp::Disable; TexArg colorArg1 = TexArg::Texture, colorArg2 = TexArg::Current;
		TexOp alphaOp = TexOp::Disable; TexArg alphaArg1 = TexArg::Texture, alphaArg2 = TexArg::Current;
		TexCoordGen texGen = TexCoordGen::PassThru;
		uint8_t texCoordIndex = 0;
		bool textureTransform = false; // D3DTTFF_COUNT2/3 via texture matrix
	};

	constexpr uint32_t kMaxTextureStages = 2; // the client uses stages 0 and 1

	struct FixedFunctionState
	{
		std::array<TextureStage, kMaxTextureStages> stages{};
		bool lighting = false;
		bool specular = false;
		bool normalizeNormals = false;
		bool vertexColor = true;           // D3DRS_COLORVERTEX / diffuse material source
		bool alphaTest = false;
		CompareFunc alphaFunc = CompareFunc::Greater;
		FogMode fog = FogMode::None;       // vertex/table fog collapse to one shader path
		bool pretransformed = false;       // XYZRHW: shader uses an ortho matrix
	};

	enum class VertexSemantic : uint8_t { Position, PositionT, Normal, Color0, Color1, TexCoord0, TexCoord1, BlendWeight, BlendIndices };
	// Color_BGRA8: a D3DCOLOR in memory (B, G, R, A bytes). D3D11 reads it as
	// B8G8R8A8_UNORM; backends without a BGRA vertex format read RGBA and the
	// shaders swizzle (FF_SDL in ff_common.hlsli).
	enum class VertexFormat : uint8_t { Float2, Float3, Float4, UByte4_UNorm, UByte4, Color_BGRA8 };

	struct VertexAttribute { VertexSemantic semantic; VertexFormat format; uint16_t offset; uint8_t slot = 0; };

	struct VertexLayout
	{
		std::span<const VertexAttribute> attributes;
		std::array<uint16_t, 4> strides{}; // per slot
	};

	enum class ShaderFormat : uint8_t { DXBC, DXIL, SPIRV, MSL, MetalLib, GLSL }; // GLSL: OpenGL ES 3.00 source text

	// Raw shader for special cases (SpeedTree). The uber-shader variants come
	// from the backend's shader pack instead (PipelineDesc::ffLayout/ffStages).
	struct ShaderBytecode
	{
		std::span<const std::byte> code; const char* entry = "main";
		ShaderFormat format = ShaderFormat::DXBC;
		uint8_t samplers = 0, uniformBuffers = 0, storageBuffers = 0, storageTextures = 0;
	};

	struct PipelineDesc
	{
		ShaderBytecode vertexShader, pixelShader;   // empty = uber-shader variant from fixedFunction
		VertexLayout layout;
		PrimitiveTopology topology = PrimitiveTopology::TriangleList;
		BlendState blend; DepthStencilState depthStencil; RasterState raster;
		FixedFunctionState fixedFunction;
		Format colorFormat = Format::BGRA8_UNorm, depthFormat = Format::D24_UNorm_S8_UInt;
		uint8_t sampleCount = 1;
		// Uber-shader variant (empty shaders above): vertex layout id and the
		// number of evaluated texture stages, see ff/FFTranslator.h.
		uint8_t ffLayout = 0, ffStages = 2;
		// Post-processing pixel shader from the pack instead of the uber-shader
		// pixel variant (0 = none; 16 = CAS sharpening). SDL3 GPU only.
		uint8_t ffPixelKey = 0;
		// m2mp: sun shadow receiver variant of the uber-shader (vertex key
		// 0x100 | layout, pixel key 32 + stages, shadow atlas in texture slot 3,
		// constants in BindGroup::Frame). SDL3 GPU only.
		bool ffShadowReceiver = false;
		const char* debugName = nullptr;
	};

	// ------------------------------------------------------------ objects

	class Buffer { public: virtual ~Buffer() = default; virtual const BufferDesc& Desc() const = 0; };
	class Texture { public: virtual ~Texture() = default; virtual const TextureDesc& Desc() const = 0; };
	class Sampler { public: virtual ~Sampler() = default; };
	class Pipeline { public: virtual ~Pipeline() = default; virtual uint64_t Hash() const = 0; };

	// Binding groups: Frame, Material, Object.
	enum class BindGroup : uint8_t { Frame = 0, Material = 1, Object = 2 };

	enum class LoadOp : uint8_t { Load, Clear, DontCare };
	enum class StoreOp : uint8_t { Store, DontCare };

	struct ColorAttachment { Texture* target = nullptr; LoadOp load = LoadOp::Clear; StoreOp store = StoreOp::Store; Color clear{}; Texture* resolveTarget = nullptr; };
	struct DepthAttachment { Texture* target = nullptr; LoadOp load = LoadOp::Clear; StoreOp store = StoreOp::DontCare; float clearDepth = 1.0f; uint8_t clearStencil = 0; };

	// target == nullptr in color[0] means the current swapchain back buffer.
	struct RenderPassDesc
	{
		std::array<ColorAttachment, 4> color{}; uint8_t colorCount = 1;
		DepthAttachment depth{};
		bool hasDepth = false;
	};

	class CommandList
	{
	public:
		virtual ~CommandList() = default;
		virtual void BeginRenderPass(const RenderPassDesc& pass) = 0;
		virtual void EndRenderPass() = 0;
		virtual void SetPipeline(Pipeline* pipeline) = 0;
		virtual void SetViewport(const Viewport& vp) = 0;
		virtual void SetScissor(const Rect& rect) = 0;
		virtual void SetBlendFactor(const Color& factor) = 0;     // D3DRS_TEXTUREFACTOR / blend factor
		virtual void SetStencilRef(uint8_t ref) = 0;
		virtual void SetVertexBuffer(uint32_t slot, Buffer* buffer, uint32_t offset = 0) = 0;
		virtual void SetIndexBuffer(Buffer* buffer, IndexType type, uint32_t offset = 0) = 0;
		virtual void SetUniforms(BindGroup group, Buffer* buffer, uint32_t offset = 0, uint32_t size = 0) = 0;
		virtual void SetTexture(BindGroup group, uint32_t slot, Texture* texture) = 0;
		virtual void SetSampler(BindGroup group, uint32_t slot, Sampler* sampler) = 0;
		// Per-frame upload ring: copies data and returns the offset inside the ring buffer.
		virtual uint32_t UploadDynamic(Buffer* ring, const void* data, uint32_t size) = 0;
		virtual void UpdateBuffer(Buffer* buffer, const void* data, uint32_t size, uint32_t offset = 0) = 0;
		virtual void UpdateTexture(Texture* texture, uint32_t mip, uint32_t layer, const SubresourceData& data, const Rect* region = nullptr) = 0;
		virtual void Draw(uint32_t vertexCount, uint32_t firstVertex = 0, uint32_t instanceCount = 1, uint32_t firstInstance = 0) = 0;
		virtual void DrawIndexed(uint32_t indexCount, uint32_t firstIndex = 0, int32_t baseVertex = 0, uint32_t instanceCount = 1, uint32_t firstInstance = 0) = 0;
	};

	// ------------------------------------------------------------ swapchain

	enum class HdrMode : uint8_t { Off, Auto, ScRGB, HDR10 };

	struct SwapchainDesc
	{
		void* nativeWindow = nullptr; // D3D11: HWND. SDL3 GPU: SDL_Window* (claimed for the device)
		uint32_t width = 0, height = 0;
		uint32_t bufferCount = 2;
		bool vsync = true;
		bool allowTearing = true;     // used when vsync is off and the system supports it
		HdrMode hdr = HdrMode::Off;
	};

	struct DisplayHdrInfo
	{
		bool supported = false;       // output reports an HDR color space
		float minLuminance = 0, maxLuminance = 0, maxFullFrameLuminance = 0; // nits
	};

	class Swapchain
	{
	public:
		virtual ~Swapchain() = default;
		virtual bool Resize(uint32_t width, uint32_t height) = 0;
		virtual bool Present() = 0;
		virtual void SetVsync(bool on) = 0;
		virtual Texture* BackBuffer() = 0;
		virtual Format BackBufferFormat() const = 0;
		virtual ColorSpace ActiveColorSpace() const = 0;
		virtual DisplayHdrInfo HdrInfo() const = 0;
		virtual uint32_t Width() const = 0;
		virtual uint32_t Height() const = 0;
	};

	// ------------------------------------------------------------ device

	// Driver below the SDL3 GPU backend. Auto: SDL picks (Metal on Apple,
	// D3D12 or Vulkan on Windows, Vulkan on Linux).
	enum class Api : uint8_t { Auto, D3D12, Vulkan, Metal };

	struct DeviceDesc
	{
		Backend backend = Backend::D3D11;
		Api api = Api::Auto;              // SDL3 GPU only
		const char* shaderPack = nullptr; // SDL3 GPU, GLES3: folder of the compiled uber-shader pack
		void* window = nullptr;           // GLES3: SDL_Window* (SDL_WINDOW_OPENGL) that gets the context; null = hidden window
		FeatureLevel minFeatureLevel = FeatureLevel::Level_9_3;
		FeatureLevel maxFeatureLevel = FeatureLevel::Level_11_1; // cap for low-end tests
		bool software = false;        // WARP / software rasterizer
		bool debug = false;           // validation layer if installed
	};

	struct DeviceCaps
	{
		FeatureLevel featureLevel = FeatureLevel::Level_9_3;
		std::string adapterName;
		uint64_t dedicatedVideoMemory = 0;
		bool software = false;
		uint32_t maxTextureSize = 2048;
		bool instancing = false;
		bool computeShaders = false;
		bool depthTextureSampling = false; // shadow maps without a color copy
		bool bcTextures = true;
		bool samplerBorder = true;         // false: Border address mode falls back to Clamp
		std::string apiName;               // "direct3d11", "direct3d12", "vulkan", "metal"
	};

	// Low-end profile: chosen from the feature level.
	enum class Profile : uint8_t { Performance, Balanced, Quality };
	constexpr Profile DefaultProfile(FeatureLevel level)
	{
		return level <= FeatureLevel::Level_10_0 ? Profile::Performance
			: level < FeatureLevel::Level_11_0 ? Profile::Balanced : Profile::Quality;
	}

	const char* ToString(FeatureLevel level);
	const char* ToString(Backend backend);

	class Device
	{
	public:
		virtual ~Device() = default;
		virtual const DeviceCaps& Caps() const = 0;
		virtual Backend GetBackend() const = 0;

		virtual std::unique_ptr<Swapchain> CreateSwapchain(const SwapchainDesc& desc) = 0;
		virtual std::unique_ptr<Buffer> CreateBuffer(const BufferDesc& desc) = 0;
		virtual std::unique_ptr<Texture> CreateTexture(const TextureDesc& desc, std::span<const SubresourceData> initial = {}) = 0;
		virtual std::unique_ptr<Sampler> CreateSampler(const SamplerDesc& desc) = 0;
		virtual std::unique_ptr<Pipeline> CreatePipeline(const PipelineDesc& desc) = 0;
		virtual bool SupportsSampleCount(Format format, uint8_t samples) const = 0;

		// Last error text of a failed Create* call (shader/pipeline validation).
		virtual const std::string& LastError() const = 0;

		// Command list contract (all backends): uploads (UpdateBuffer,
		// UpdateTexture, UploadDynamic) may be issued inside a render pass and are
		// visible from the next draw on. A texture must not be sampled while it is
		// a target of the running pass. D3D11 executes immediately, SDL3 GPU
		// records per pass and replays the copies first.
		virtual CommandList& BeginFrame() = 0;
		virtual void EndFrame() = 0;

		// Reads mip 0 of a render-target texture as tightly packed 8-bit RGBA
		// (screenshots, backend image comparison). Call outside BeginFrame/EndFrame;
		// waits for the GPU. Returns false if the backend or format cannot.
		virtual bool ReadTexture(Texture* texture, std::vector<uint8_t>& rgba) { (void)texture; rgba.clear(); return false; }

		// Whether the shader pack has a variant (stage 0 vertex, 1 pixel) for
		// the key; backends without a pack answer false.
		virtual bool HasShaderVariant(uint8_t stage, uint32_t key) const { (void)stage; (void)key; return false; }

		// m2mp: GPU time per frame (development measurement, slows the frame
		// down: EndFrame waits for the GPU). GpuFrameMs averages the frames
		// since its last call; -1 when off or not supported by the backend.
		virtual void SetGpuTiming(bool on) { (void)on; }
		virtual float GpuFrameMs() { return -1.0f; }
	};

	// Factory. Returns nullptr and fills *error on failure.
	std::unique_ptr<Device> CreateDevice(const DeviceDesc& desc, std::string* error = nullptr);
}
