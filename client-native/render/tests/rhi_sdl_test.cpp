// SPDX-License-Identifier: MIT
// rhi_sdl_test - end-to-end test of the SDL3 GPU and GLES3 backends with the uber-shader:
// DX9 states -> FFTranslator -> pipeline/sampler/constants -> draw into an
// offscreen target -> read back -> check pixels. Then a few frames to a window.
// SDL3 GPU runs on Windows (D3D12/Vulkan), Linux (Vulkan) and macOS (Metal);
// GLES3 in the browser (WebGL2, Emscripten build) and on OpenGL ES 3.0 drivers.
//   rhi_sdl_test [--backend sdl3gpu|gles3] [--api d3d12|vulkan|metal] [--pack <folder>] [--show] [--frames N] [--out file.ppm]
//                [--decode-bc]   (GLES3: decode BC textures on the CPU, as on devices without S3TC)
// In the browser the arguments come from the page address: m2mp-rhi-test.html?--decode-bc
#include "../RHI.h"
#include "../ff/FFTranslator.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <cstring>
#include <unordered_map>

using namespace rhi;
using namespace rhi::dx9;
using namespace rhi::ff;

namespace
{
	struct Ctx
	{
		Device* dev = nullptr;
		FFTranslator tr;
		std::unordered_map<uint64_t, std::unique_ptr<Pipeline>> pipelines;
		std::unordered_map<uint64_t, std::unique_ptr<Sampler>> samplers;
		std::unique_ptr<Buffer> cbTransforms, cbState, ring;
		uint32_t pipelineMisses = 0;
		uint8_t samples = 1;

		Pipeline* GetPipeline(uint32_t primType)
		{
			PipelineKey k = tr.Key(primType);
			k.sampleCount = samples;
			const uint64_t h = k.Hash();
			auto it = pipelines.find(h);
			if (it != pipelines.end()) return it->second.get();
			PipelineDesc pd; ToPipelineDesc(k, pd);
			auto p = dev->CreatePipeline(pd);
			if (!p) { std::printf("FAIL: pipeline: %s\n", dev->LastError().c_str()); return nullptr; }
			++pipelineMisses;
			return (pipelines[h] = std::move(p)).get();
		}

		Sampler* GetSampler(uint32_t stage)
		{
			const SamplerKey k = tr.Sampler(stage);
			auto& s = samplers[k.Hash()];
			if (!s) { SamplerDesc sd; ToSamplerDesc(k, sd); s = dev->CreateSampler(sd); }
			return s.get();
		}

		// What the RhiSink of the CStateManager does per DrawPrimitiveUP.
		bool DrawUP(CommandList& cmd, uint32_t primType, uint32_t primCount, const void* verts, uint32_t stride, Texture* tex0)
		{
			Pipeline* p = GetPipeline(primType);
			if (!p) return false;
			cmd.SetPipeline(p);
			if (tr.DirtyMask() & D_TRANSFORM || true) { const auto& t = tr.Transforms(); cmd.UpdateBuffer(cbTransforms.get(), &t, sizeof(t)); }
			{ const auto& s = tr.State(); cmd.UpdateBuffer(cbState.get(), &s, sizeof(s)); }
			cmd.SetUniforms(BindGroup::Object, cbTransforms.get());
			cmd.SetUniforms(BindGroup::Material, cbState.get());
			cmd.SetTexture(BindGroup::Material, 0, tex0);
			cmd.SetSampler(BindGroup::Material, 0, GetSampler(0));
			const uint32_t n = FFTranslator::VertexCount(primType, primCount);
			const uint32_t off = cmd.UploadDynamic(ring.get(), verts, n * stride);
			if (off == UINT32_MAX) { std::printf("FAIL: ring\n"); return false; }
			cmd.SetVertexBuffer(0, ring.get(), off);
			cmd.Draw(n, 0);
			return true;
		}
	};

	struct VtxRHW { float x, y, z, rhw; uint32_t color; float u, v; };
	struct VtxXYZ { float x, y, z; float u, v; };

	int g_fail = 0;
	void CheckPixel(const std::vector<uint8_t>& img, uint32_t w, uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, const char* what)
	{
		const uint8_t* p = &img[(size_t(y) * w + x) * 4];
		const bool ok = std::abs(p[0] - r) <= 2 && std::abs(p[1] - g) <= 2 && std::abs(p[2] - b) <= 2;
		std::printf("%s pixel(%u,%u) = %3d %3d %3d, expected %3d %3d %3d: %s\n", ok ? "  " : "!!", x, y, p[0], p[1], p[2], r, g, b, what);
		if (!ok) ++g_fail;
	}

	void SetupDefaultState(FFTranslator& t)
	{
		// excerpt of CStateManager::SetDefaultState
		t.SetRenderState(RS_CULLMODE, CULL_NONE);   // the test quads are clockwise, CULL_CW would drop them
		t.SetRenderState(RS_LIGHTING, 0);
		t.SetRenderState(RS_SRCBLEND, BLEND_SRCALPHA);
		t.SetRenderState(RS_DESTBLEND, BLEND_INVSRCALPHA);
		t.SetRenderState(RS_ZENABLE, 0);
		t.SetRenderState(RS_COLORVERTEX, 0);
		t.SetTextureStageState(0, TSS_COLOROP, TOP_MODULATE);
		t.SetTextureStageState(0, TSS_COLORARG1, TA_TEXTURE);
		t.SetTextureStageState(0, TSS_COLORARG2, TA_DIFFUSE);
		t.SetTextureStageState(0, TSS_ALPHAOP, TOP_MODULATE);
		t.SetTextureStageState(0, TSS_ALPHAARG1, TA_TEXTURE);
		t.SetTextureStageState(0, TSS_ALPHAARG2, TA_DIFFUSE);
		t.SetSamplerState(0, SAMP_MINFILTER, TEXF_POINT);
		t.SetSamplerState(0, SAMP_MAGFILTER, TEXF_POINT);
	}
}

int main(int argc, char** argv)
{
	DeviceDesc dd;
	dd.backend = Backend::SDL3GPU;
	dd.shaderPack = "shaders";
#if defined(__EMSCRIPTEN__)
	dd.backend = Backend::GLES3;   // the browser has WebGL2 only
#endif
	bool show = false;
	int frames = 30;
	const char* outFile = nullptr;
	for (int i = 1; i < argc; ++i)
	{
		if (!strcmp(argv[i], "--api") && i + 1 < argc)
		{
			const char* a = argv[++i];
			dd.api = !strcmp(a, "d3d12") ? Api::D3D12 : !strcmp(a, "vulkan") ? Api::Vulkan : !strcmp(a, "metal") ? Api::Metal : Api::Auto;
		}
		else if (!strcmp(argv[i], "--backend") && i + 1 < argc)
			dd.backend = !strcmp(argv[++i], "gles3") ? Backend::GLES3 : Backend::SDL3GPU;
		else if (!strcmp(argv[i], "--pack") && i + 1 < argc) dd.shaderPack = argv[++i];
		else if (!strcmp(argv[i], "--show")) show = true;
		else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--out") && i + 1 < argc) outFile = argv[++i];
		else if (!strcmp(argv[i], "--debug")) dd.debug = true;
		else if (!strcmp(argv[i], "--decode-bc")) SDL_SetHint("M2MP_GLES3_DECODE_BC", "1"); // GLES3: BC without S3TC
	}

	if (!SDL_Init(SDL_INIT_VIDEO)) { std::printf("FAIL: SDL_Init: %s\n", SDL_GetError()); return 1; }
	const uint32_t W = 256, H = 256;
	// GLES3: the context lives on the window, so it exists before the device
	SDL_Window* window = nullptr;
	if (dd.backend == Backend::GLES3)
	{
		window = SDL_CreateWindow("rhi_sdl_test", int(W), int(H), SDL_WINDOW_OPENGL | (show ? 0 : SDL_WINDOW_HIDDEN));
		if (!window) { std::printf("FAIL: window: %s\n", SDL_GetError()); return 1; }
		dd.window = window;
	}
	std::string err;
	auto device = CreateDevice(dd, &err);
	if (!device) { std::printf("FAIL: device: %s\n", err.c_str()); return 1; }
	std::printf("backend=%s api=%s adapter=%s bc=%d border=%d\n", ToString(device->GetBackend()), device->Caps().apiName.c_str(),
		device->Caps().adapterName.c_str(),
		int(device->Caps().bcTextures), int(device->Caps().samplerBorder));

	Ctx c;
	c.dev = device.get();
	BufferDesc ub; ub.usage = BufferUsage::Uniform; ub.memory = MemoryUsage::Dynamic;
	ub.size = sizeof(FFTransformsCB); c.cbTransforms = device->CreateBuffer(ub);
	ub.size = sizeof(FFStateCB); c.cbState = device->CreateBuffer(ub);
	BufferDesc rb; rb.usage = BufferUsage::Vertex; rb.memory = MemoryUsage::Dynamic; rb.size = 1u << 20;
	c.ring = device->CreateBuffer(rb);

	// 2x2 checker: red, green / blue, white (RGBA bytes)
	const uint32_t texels[4] = { 0xFF0000FF, 0xFF00FF00, 0xFFFF0000, 0xFFFFFFFF };
	TextureDesc td; td.format = Format::RGBA8_UNorm; td.width = td.height = 2;
	const SubresourceData tsd{ texels, 8, 16 };
	auto checker = device->CreateTexture(td, std::span<const SubresourceData>(&tsd, 1));

	TextureDesc rt; rt.format = Format::RGBA8_UNorm; rt.usage = TextureUsage::RenderTarget | TextureUsage::Sampled; rt.width = W; rt.height = H;
	auto target = device->CreateTexture(rt);
	if (!c.cbTransforms || !c.cbState || !c.ring || !checker || !target) { std::printf("FAIL: resources: %s\n", device->LastError().c_str()); return 1; }

	SetupDefaultState(c.tr);
	c.tr.SetTargetFormats(Format::RGBA8_UNorm, Format::Unknown, false);
	c.tr.SetViewport(0, 0, float(W), float(H), 0, 1);

	auto drawScene = [&](CommandList& cmd)
	{
		// 1) RHW quad, left half, vertex color yellow, untextured (white texture), triangle strip
		c.tr.SetFVF(FVF_XYZRHW | FVF_DIFFUSE | (1 << FVF_TEXCOUNT_SHIFT));
		c.tr.SetRenderState(RS_ALPHABLENDENABLE, 0);
		const VtxRHW q[4] = {
			{ 0, 0, 0.5f, 1, 0xFFFFFF00, 0, 0 }, { 128, 0, 0.5f, 1, 0xFFFFFF00, 1, 0 },
			{ 0, 256, 0.5f, 1, 0xFFFFFF00, 0, 1 }, { 128, 256, 0.5f, 1, 0xFFFFFF00, 1, 1 } };
		c.DrawUP(cmd, PT_TRIANGLESTRIP, 2, q, sizeof(VtxRHW), nullptr);

		// 2) 3D quad on the right half with the checker, through world/view/projection
		c.tr.SetFVF(FVF_XYZ | (1 << FVF_TEXCOUNT_SHIFT));
		c.tr.SetTextureStageState(0, TSS_COLORARG2, TA_CURRENT);   // no diffuse: current = white
		c.tr.SetTextureStageState(0, TSS_ALPHAARG2, TA_CURRENT);
		const float world[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
		const float view[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
		// orthographic: x 0..256 -> -1..1, y 0..256 -> 1..-1 (pixel space, y down)
		const float proj[16] = { 2.0f / W,0,0,0, 0,-2.0f / H,0,0, 0,0,1,0, -1,1,0,1 };
		c.tr.SetTransform(TS_WORLD, world); c.tr.SetTransform(TS_VIEW, view); c.tr.SetTransform(TS_PROJECTION, proj);
		const VtxXYZ t[6] = {
			{ 128, 0, 0.5f, 0, 0 }, { 256, 0, 0.5f, 1, 0 }, { 128, 256, 0.5f, 0, 1 },
			{ 256, 0, 0.5f, 1, 0 }, { 256, 256, 0.5f, 1, 1 }, { 128, 256, 0.5f, 0, 1 } };
		c.DrawUP(cmd, PT_TRIANGLELIST, 2, t, sizeof(VtxXYZ), checker.get());

		// 3) half-transparent black RHW fan over the bottom-left quarter (blend + fan -> list)
		c.tr.SetFVF(FVF_XYZRHW | FVF_DIFFUSE | (1 << FVF_TEXCOUNT_SHIFT));
		c.tr.SetTextureStageState(0, TSS_COLORARG2, TA_DIFFUSE);
		c.tr.SetTextureStageState(0, TSS_ALPHAARG2, TA_DIFFUSE);
		c.tr.SetRenderState(RS_ALPHABLENDENABLE, 1);
		const VtxRHW f[6] = { // fan written as list (the sink converts fans like this)
			{ 0, 192, 0.5f, 1, 0x80000000, 0, 0 }, { 64, 192, 0.5f, 1, 0x80000000, 0, 0 }, { 64, 256, 0.5f, 1, 0x80000000, 0, 0 },
			{ 0, 192, 0.5f, 1, 0x80000000, 0, 0 }, { 64, 256, 0.5f, 1, 0x80000000, 0, 0 }, { 0, 256, 0.5f, 1, 0x80000000, 0, 0 } };
		c.DrawUP(cmd, PT_TRIANGLEFAN, 2, f, sizeof(VtxRHW), nullptr);
		c.tr.SetRenderState(RS_ALPHABLENDENABLE, 0);
	};

	// ----- offscreen pass and readback
	{
		auto& cmd = device->BeginFrame();
		RenderPassDesc pass;
		pass.color[0].target = target.get();
		pass.color[0].clear = { 0, 0, 0.5f, 1 };
		cmd.BeginRenderPass(pass);
		drawScene(cmd);
		cmd.EndRenderPass();
		device->EndFrame();
	}
	std::vector<uint8_t> img;
	if (!device->ReadTexture(target.get(), img)) { std::printf("FAIL: readback: %s\n", device->LastError().c_str()); return 1; }
	{
		// checksum of the whole image: equal on two backends = the same picture
		uint32_t fnv = 2166136261u;
		for (uint8_t b : img) fnv = (fnv ^ b) * 16777619u;
		std::printf("image %ux%u fnv1a=%08x\n", W, H, fnv);
	}
	CheckPixel(img, W, 10, 10, 255, 255, 0, "RHW quad, vertex colour");
	CheckPixel(img, W, 160, 64, 255, 0, 0, "checker top-left = red");
	CheckPixel(img, W, 220, 64, 0, 255, 0, "checker top-right = green");
	CheckPixel(img, W, 160, 200, 0, 0, 255, "checker bottom-left = blue");
	CheckPixel(img, W, 220, 200, 255, 255, 255, "checker bottom-right = white");
	CheckPixel(img, W, 32, 224, 128, 128, 0, "50 % black over yellow (blend)");
	CheckPixel(img, W, 127, 100, 255, 255, 0, "last RHW column (D3D9 pixel centre)");
	CheckPixel(img, W, 128, 100, 255, 0, 0, "first 3D column");
	// A second LOAD pass must preserve the multisample image before resolving again.
	const uint8_t msaaSamples = device->SupportsSampleCount(Format::RGBA8_UNorm, 4) ? 4
		: device->SupportsSampleCount(Format::RGBA8_UNorm, 2) ? 2 : 1;
	if (msaaSamples > 1)
	{
		TextureDesc multiDesc = rt;
		multiDesc.usage = TextureUsage::RenderTarget;
		multiDesc.sampleCount = msaaSamples;
		auto multi = device->CreateTexture(multiDesc);
		auto resolved = device->CreateTexture(rt);
		if (!multi || !resolved) { std::printf("FAIL: MSAA resources: %s\n", device->LastError().c_str()); ++g_fail; }
		else
		{
			c.samples = msaaSamples;
			c.tr.SetFVF(FVF_XYZRHW | FVF_DIFFUSE | (1 << FVF_TEXCOUNT_SHIFT));
			c.tr.SetRenderState(RS_ALPHABLENDENABLE, 0);
			c.tr.SetTextureStageState(0, TSS_COLORARG2, TA_DIFFUSE);
			c.tr.SetTextureStageState(0, TSS_ALPHAARG2, TA_DIFFUSE);
			const VtxRHW edge[3] = {
				{ 16, 16, 0.5f, 1, 0xFFFFFFFF, 0, 0 },
				{ 112, 16, 0.5f, 1, 0xFFFFFFFF, 0, 0 },
				{ 16, 112, 0.5f, 1, 0xFFFFFFFF, 0, 0 } };
			auto& cmd = device->BeginFrame();
			for (int passIndex = 0; passIndex < 2; ++passIndex)
			{
				RenderPassDesc pass;
				pass.color[0].target = multi.get();
				pass.color[0].resolveTarget = resolved.get();
				pass.color[0].load = passIndex ? LoadOp::Load : LoadOp::Clear;
				pass.color[0].clear = { 0, 0, 0, 1 };
				cmd.BeginRenderPass(pass);
				if (!passIndex) c.DrawUP(cmd, PT_TRIANGLELIST, 1, edge, sizeof(VtxRHW), nullptr);
				cmd.EndRenderPass();
			}
			device->EndFrame();
			std::vector<uint8_t> msaaImage;
			if (!device->ReadTexture(resolved.get(), msaaImage)) { std::printf("FAIL: MSAA readback: %s\n", device->LastError().c_str()); ++g_fail; }
			else
			{
				CheckPixel(msaaImage, W, 24, 24, 255, 255, 255, "MSAA triangle interior");
				CheckPixel(msaaImage, W, 100, 100, 0, 0, 0, "MSAA triangle exterior");
				bool mixed = false;
				for (uint32_t y = 20; y < 108; ++y)
					for (uint32_t x = 20; x < 108; ++x)
					{
						const uint8_t v = msaaImage[(size_t(y) * W + x) * 4];
						if (v > 8 && v < 247) mixed = true;
					}
				if (!mixed) { std::printf("FAIL: MSAA diagonal has no mixed pixels\n"); ++g_fail; }
			}
			c.samples = 1;
		}
	}
	// Texture formats: BGRA8 (D3DCOLOR order) on the left, BC1 (DXT1) on the right.
	{
		const uint32_t bgra[4] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFFFF }; // B,G,R,A bytes: red, green / blue, white
		TextureDesc bd; bd.format = Format::BGRA8_UNorm; bd.width = bd.height = 2;
		const SubresourceData bsd{ bgra, 8, 16 };
		auto texBgra = device->CreateTexture(bd, std::span<const SubresourceData>(&bsd, 1));
		// one 4x4 block: colour 0 red, colour 1 blue; rows 0-1 index 0, rows 2-3 index 1
		const uint8_t bc1[8] = { 0x00, 0xF8, 0x1F, 0x00, 0x00, 0x00, 0x55, 0x55 };
		TextureDesc cd; cd.format = Format::BC1_UNorm; cd.width = cd.height = 4;
		const SubresourceData csd{ bc1, 8, 8 };
		auto texBc1 = device->CreateTexture(cd, std::span<const SubresourceData>(&csd, 1));
		auto fmtTarget = device->CreateTexture(rt);
		if (!texBgra || !texBc1 || !fmtTarget) { std::printf("FAIL: format textures: %s\n", device->LastError().c_str()); ++g_fail; }
		else
		{
			c.tr.SetFVF(FVF_XYZ | (1 << FVF_TEXCOUNT_SHIFT));
			c.tr.SetTextureStageState(0, TSS_COLORARG2, TA_CURRENT);
			c.tr.SetTextureStageState(0, TSS_ALPHAARG2, TA_CURRENT);
			c.tr.SetRenderState(RS_ALPHABLENDENABLE, 0);
			auto quad = [&](CommandList& cmd, float x0, float x1, Texture* t)
			{
				const VtxXYZ v[6] = {
					{ x0, 0, 0.5f, 0, 0 }, { x1, 0, 0.5f, 1, 0 }, { x0, 256, 0.5f, 0, 1 },
					{ x1, 0, 0.5f, 1, 0 }, { x1, 256, 0.5f, 1, 1 }, { x0, 256, 0.5f, 0, 1 } };
				c.DrawUP(cmd, PT_TRIANGLELIST, 2, v, sizeof(VtxXYZ), t);
			};
			auto& cmd = device->BeginFrame();
			RenderPassDesc pass;
			pass.color[0].target = fmtTarget.get();
			cmd.BeginRenderPass(pass);
			quad(cmd, 0, 128, texBgra.get());
			quad(cmd, 128, 256, texBc1.get());
			cmd.EndRenderPass();
			device->EndFrame();
			std::vector<uint8_t> fmtImage;
			if (!device->ReadTexture(fmtTarget.get(), fmtImage)) { std::printf("FAIL: format readback: %s\n", device->LastError().c_str()); ++g_fail; }
			else
			{
				CheckPixel(fmtImage, W, 32, 64, 255, 0, 0, "BGRA8 top-left = red");
				CheckPixel(fmtImage, W, 96, 64, 0, 255, 0, "BGRA8 top-right = green");
				CheckPixel(fmtImage, W, 32, 200, 0, 0, 255, "BGRA8 bottom-left = blue");
				CheckPixel(fmtImage, W, 192, 32, 255, 0, 0, "BC1 rows 0-1 = red");
				CheckPixel(fmtImage, W, 192, 224, 0, 0, 255, "BC1 rows 2-3 = blue");
			}
			// 16-bit formats of the low quality setting, one texel each: 565 red, 1555 green, 4444 blue
			const uint16_t t565 = 0xF800, t1555 = 0x83E0, t4444 = 0xF00F;
			const Format f16[3] = { Format::B5G6R5_UNorm, Format::B5G5R5A1_UNorm, Format::B4G4R4A4_UNorm };
			const uint16_t* d16[3] = { &t565, &t1555, &t4444 };
			std::unique_ptr<Texture> tex16[3];
			for (int i = 0; i < 3; ++i)
			{
				TextureDesc d; d.format = f16[i]; d.width = d.height = 1;
				const SubresourceData sd{ d16[i], 2, 2 };
				tex16[i] = device->CreateTexture(d, std::span<const SubresourceData>(&sd, 1));
				if (!tex16[i]) { std::printf("FAIL: 16-bit texture %d: %s\n", i, device->LastError().c_str()); ++g_fail; }
			}
			if (tex16[0] && tex16[1] && tex16[2])
			{
				auto& cmd2 = device->BeginFrame();
				RenderPassDesc pass2;
				pass2.color[0].target = fmtTarget.get();
				cmd2.BeginRenderPass(pass2);
				quad(cmd2, 0, 85, tex16[0].get());
				quad(cmd2, 85, 170, tex16[1].get());
				quad(cmd2, 170, 256, tex16[2].get());
				cmd2.EndRenderPass();
				device->EndFrame();
				if (device->ReadTexture(fmtTarget.get(), fmtImage))
				{
					CheckPixel(fmtImage, W, 40, 128, 255, 0, 0, "B5G6R5 = red");
					CheckPixel(fmtImage, W, 128, 128, 0, 255, 0, "B5G5R5A1 = green");
					CheckPixel(fmtImage, W, 210, 128, 0, 0, 255, "B4G4R4A4 = blue");
				}
				else { std::printf("FAIL: 16-bit readback\n"); ++g_fail; }
			}
		}
	}
	if (outFile)
	{
		if (FILE* f = std::fopen(outFile, "wb"))
		{
			std::fprintf(f, "P6\n%u %u\n255\n", W, H);
			for (size_t i = 0; i < img.size(); i += 4) std::fwrite(&img[i], 1, 3, f);
			std::fclose(f);
		}
	}
	std::printf("pipelines created: %u\n", c.pipelineMisses);

	// ----- window frames (swapchain)
	if (!window) window = SDL_CreateWindow("rhi_sdl_test", int(W), int(H), show ? 0 : SDL_WINDOW_HIDDEN);
	auto swap = window ? device->CreateSwapchain(SwapchainDesc{ window, W, H }) : nullptr;
	int presented = 0;
	if (!swap) { std::printf("FAIL: swapchain: %s\n", device->LastError().c_str()); ++g_fail; }
	else
	{
		c.tr.SetTargetFormats(swap->BackBufferFormat(), Format::Unknown, false);
		for (int fr = 0; fr < frames; ++fr)
		{
			SDL_Event e;
			while (SDL_PollEvent(&e)) {}
			auto& cmd = device->BeginFrame();
			RenderPassDesc pass;
			pass.color[0].clear = { 0.1f, 0.2f + fr / 120.0f, 0.4f, 1 };
			cmd.BeginRenderPass(pass);
			drawScene(cmd);
			cmd.EndRenderPass();
			device->EndFrame();
			if (swap->Present()) ++presented;
		}
		std::printf("presented %d/%d frames, pipelines total %u\n", presented, frames, c.pipelineMisses);
		if (presented < frames - 2) ++g_fail; // hidden windows may skip the first frames
	}
	swap.reset();
	c.pipelines.clear(); c.samplers.clear();
	c.cbTransforms.reset(); c.cbState.reset(); c.ring.reset(); checker.reset(); target.reset();
	device.reset();
	if (window) SDL_DestroyWindow(window);
	SDL_Quit();
	std::printf(g_fail ? "FAIL (%d)\n" : "OK\n", g_fail);
	return g_fail ? 1 : 0;
}
