// SPDX-License-Identifier: MIT
// D3D11Device.cpp - D3D11 backend of the RHI.
// State: device + feature-level fallback + WARP, flip-model swapchain with
// optional HDR (scRGB / HDR10), buffers, textures, samplers, clear/present.
// Pipelines (uber-shader) follow later.
#include "D3D11Device.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

using Microsoft::WRL::ComPtr;

namespace rhi::d3d11
{
	namespace
	{
		constexpr D3D_FEATURE_LEVEL kLevels[] = {
			D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
			D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3 };

		D3D_FEATURE_LEVEL ToD3D(FeatureLevel l)
		{
			switch (l)
			{
			case FeatureLevel::Level_9_3: return D3D_FEATURE_LEVEL_9_3;
			case FeatureLevel::Level_10_0: return D3D_FEATURE_LEVEL_10_0;
			case FeatureLevel::Level_10_1: return D3D_FEATURE_LEVEL_10_1;
			case FeatureLevel::Level_11_0: return D3D_FEATURE_LEVEL_11_0;
			default: return D3D_FEATURE_LEVEL_11_1;
			}
		}

		FeatureLevel FromD3D(D3D_FEATURE_LEVEL l)
		{
			if (l >= D3D_FEATURE_LEVEL_11_1) return FeatureLevel::Level_11_1;
			if (l >= D3D_FEATURE_LEVEL_11_0) return FeatureLevel::Level_11_0;
			if (l >= D3D_FEATURE_LEVEL_10_1) return FeatureLevel::Level_10_1;
			if (l >= D3D_FEATURE_LEVEL_10_0) return FeatureLevel::Level_10_0;
			return FeatureLevel::Level_9_3;
		}

		DXGI_FORMAT ToDXGI(Format f)
		{
			switch (f)
			{
			case Format::RGBA8_UNorm: return DXGI_FORMAT_R8G8B8A8_UNORM;
			case Format::RGBA8_UNorm_sRGB: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
			case Format::BGRA8_UNorm: return DXGI_FORMAT_B8G8R8A8_UNORM;
			case Format::BGRA8_UNorm_sRGB: return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
			case Format::B5G6R5_UNorm: return DXGI_FORMAT_B5G6R5_UNORM;
			case Format::B5G5R5A1_UNorm: return DXGI_FORMAT_B5G5R5A1_UNORM;
			case Format::B4G4R4A4_UNorm: return DXGI_FORMAT_B4G4R4A4_UNORM;
			case Format::RGB10A2_UNorm: return DXGI_FORMAT_R10G10B10A2_UNORM;
			case Format::RGBA16_Float: return DXGI_FORMAT_R16G16B16A16_FLOAT;
			case Format::R8_UNorm: return DXGI_FORMAT_R8_UNORM;
			case Format::R16_Float: return DXGI_FORMAT_R16_FLOAT;
			case Format::R32_Float: return DXGI_FORMAT_R32_FLOAT;
			case Format::BC1_UNorm: return DXGI_FORMAT_BC1_UNORM;
			case Format::BC2_UNorm: return DXGI_FORMAT_BC2_UNORM;
			case Format::BC3_UNorm: return DXGI_FORMAT_BC3_UNORM;
			case Format::D16_UNorm: return DXGI_FORMAT_D16_UNORM;
			case Format::D24_UNorm_S8_UInt: return DXGI_FORMAT_D24_UNORM_S8_UINT;
			case Format::D32_Float: return DXGI_FORMAT_D32_FLOAT;
			default: return DXGI_FORMAT_UNKNOWN;
			}
		}

		D3D11_TEXTURE_ADDRESS_MODE ToD3D(AddressMode m)
		{
			switch (m)
			{
			case AddressMode::Mirror: return D3D11_TEXTURE_ADDRESS_MIRROR;
			case AddressMode::Clamp: return D3D11_TEXTURE_ADDRESS_CLAMP;
			case AddressMode::Border: return D3D11_TEXTURE_ADDRESS_BORDER;
			default: return D3D11_TEXTURE_ADDRESS_WRAP;
			}
		}

		std::string Narrow(const wchar_t* w)
		{
			int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
			std::string s(n > 0 ? n - 1 : 0, '\0');
			if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
			return s;
		}

		// ---------------------------------------------------------- resources

		class D3D11Buffer final : public Buffer
		{
		public:
			D3D11Buffer(const BufferDesc& d, ComPtr<ID3D11Buffer> b) : m_desc(d), m_buffer(std::move(b)) { m_desc.initialData = nullptr; }
			const BufferDesc& Desc() const override { return m_desc; }
			ID3D11Buffer* Get() const { return m_buffer.Get(); }
		private:
			BufferDesc m_desc;
			ComPtr<ID3D11Buffer> m_buffer;
		};

		class D3D11Texture final : public Texture
		{
		public:
			TextureDesc desc;
			ComPtr<ID3D11Resource> resource;
			ComPtr<ID3D11ShaderResourceView> srv;
			ComPtr<ID3D11RenderTargetView> rtv;
			ComPtr<ID3D11DepthStencilView> dsv;
			const TextureDesc& Desc() const override { return desc; }
		};

		class D3D11Sampler final : public Sampler
		{
		public:
			ComPtr<ID3D11SamplerState> state;
		};

		// ---------------------------------------------------------- command list (immediate context)

		class D3D11CommandList final : public CommandList
		{
		public:
			ComPtr<ID3D11DeviceContext> ctx;
			Texture* backBuffer = nullptr;

			void BeginRenderPass(const RenderPassDesc& pass) override
			{
				ID3D11RenderTargetView* rtvs[4] = {};
				uint32_t w = 0, h = 0;
				for (uint8_t i = 0; i < pass.colorCount && i < 4; ++i)
				{
					auto* t = static_cast<D3D11Texture*>(pass.color[i].target ? pass.color[i].target : (i == 0 ? backBuffer : nullptr));
					if (!t) continue;
					rtvs[i] = t->rtv.Get();
					if (i == 0) { w = t->desc.width; h = t->desc.height; }
					if (pass.color[i].load == LoadOp::Clear && rtvs[i])
						ctx->ClearRenderTargetView(rtvs[i], &pass.color[i].clear.r);
				}
				ID3D11DepthStencilView* dsv = nullptr;
				if (pass.hasDepth && pass.depth.target)
				{
					dsv = static_cast<D3D11Texture*>(pass.depth.target)->dsv.Get();
					if (dsv && pass.depth.load == LoadOp::Clear)
						ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, pass.depth.clearDepth, pass.depth.clearStencil);
				}
				ctx->OMSetRenderTargets(pass.colorCount, rtvs, dsv);
				if (w && h) SetViewport({ 0, 0, float(w), float(h), 0, 1 });
			}

			void EndRenderPass() override { ctx->OMSetRenderTargets(0, nullptr, nullptr); }
			void SetPipeline(Pipeline*) override {}  // not yet implemented
			void SetViewport(const Viewport& v) override
			{
				D3D11_VIEWPORT vp{ v.x, v.y, v.width, v.height, v.minDepth, v.maxDepth };
				ctx->RSSetViewports(1, &vp);
			}
			void SetScissor(const Rect& r) override { D3D11_RECT rc{ r.left, r.top, r.right, r.bottom }; ctx->RSSetScissorRects(1, &rc); }
			void SetBlendFactor(const Color& c) override { m_blendFactor = c; }
			void SetStencilRef(uint8_t ref) override { m_stencilRef = ref; }
			void SetVertexBuffer(uint32_t slot, Buffer* b, uint32_t offset) override
			{
				ID3D11Buffer* buf = b ? static_cast<D3D11Buffer*>(b)->Get() : nullptr;
				UINT stride = b ? b->Desc().stride : 0;
				ctx->IASetVertexBuffers(slot, 1, &buf, &stride, &offset);
			}
			void SetIndexBuffer(Buffer* b, IndexType t, uint32_t offset) override
			{
				ctx->IASetIndexBuffer(b ? static_cast<D3D11Buffer*>(b)->Get() : nullptr, t == IndexType::UInt16 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT, offset);
			}
			void SetUniforms(BindGroup g, Buffer* b, uint32_t, uint32_t) override
			{
				// Offsets need ID3D11DeviceContext1 (11_1); binding through the upload ring is not yet implemented.
				ID3D11Buffer* buf = b ? static_cast<D3D11Buffer*>(b)->Get() : nullptr;
				ctx->VSSetConstantBuffers(UINT(g), 1, &buf);
				ctx->PSSetConstantBuffers(UINT(g), 1, &buf);
			}
			void SetTexture(BindGroup g, uint32_t slot, Texture* t) override
			{
				ID3D11ShaderResourceView* srv = t ? static_cast<D3D11Texture*>(t)->srv.Get() : nullptr;
				ctx->PSSetShaderResources(UINT(g) * 4 + slot, 1, &srv);
			}
			void SetSampler(BindGroup g, uint32_t slot, Sampler* s) override
			{
				ID3D11SamplerState* st = s ? static_cast<D3D11Sampler*>(s)->state.Get() : nullptr;
				ctx->PSSetSamplers(UINT(g) * 4 + slot, 1, &st);
			}
			uint32_t UploadDynamic(Buffer* ring, const void* data, uint32_t size) override
			{
				auto* b = static_cast<D3D11Buffer*>(ring);
				const uint32_t cap = b->Desc().size;
				if (size > cap) return UINT32_MAX;
				D3D11_MAP mode = D3D11_MAP_WRITE_NO_OVERWRITE;
				if (m_ringOffset + size > cap || m_ringBuffer != ring) { mode = D3D11_MAP_WRITE_DISCARD; m_ringOffset = 0; m_ringBuffer = ring; }
				D3D11_MAPPED_SUBRESOURCE m{};
				if (FAILED(ctx->Map(b->Get(), 0, mode, 0, &m))) return UINT32_MAX;
				memcpy(static_cast<uint8_t*>(m.pData) + m_ringOffset, data, size);
				ctx->Unmap(b->Get(), 0);
				const uint32_t at = m_ringOffset;
				m_ringOffset += (size + 15u) & ~15u;
				return at;
			}
			void UpdateBuffer(Buffer* b, const void* data, uint32_t size, uint32_t offset) override
			{
				auto* buf = static_cast<D3D11Buffer*>(b);
				if (buf->Desc().memory == MemoryUsage::Dynamic)
				{
					D3D11_MAPPED_SUBRESOURCE m{};
					if (SUCCEEDED(ctx->Map(buf->Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
					{
						memcpy(static_cast<uint8_t*>(m.pData) + offset, data, size);
						ctx->Unmap(buf->Get(), 0);
					}
					return;
				}
				D3D11_BOX box{ offset, 0, 0, offset + size, 1, 1 };
				const bool isUniform = buf->Desc().usage & BufferUsage::Uniform;
				ctx->UpdateSubresource(buf->Get(), 0, isUniform ? nullptr : &box, data, 0, 0);
			}
			void UpdateTexture(Texture* t, uint32_t mip, uint32_t layer, const SubresourceData& d, const Rect* r) override
			{
				auto* tex = static_cast<D3D11Texture*>(t);
				const UINT sub = D3D11CalcSubresource(mip, layer, tex->desc.mipLevels);
				D3D11_BOX box{};
				if (r) box = { UINT(r->left), UINT(r->top), 0, UINT(r->right), UINT(r->bottom), 1 };
				ctx->UpdateSubresource(tex->resource.Get(), sub, r ? &box : nullptr, d.data, d.rowPitch, d.slicePitch);
			}
			void Draw(uint32_t vc, uint32_t fv, uint32_t ic, uint32_t fi) override
			{
				if (ic == 1 && fi == 0) ctx->Draw(vc, fv); else ctx->DrawInstanced(vc, ic, fv, fi);
			}
			void DrawIndexed(uint32_t ic, uint32_t fi, int32_t bv, uint32_t inst, uint32_t finst) override
			{
				if (inst == 1 && finst == 0) ctx->DrawIndexed(ic, fi, bv); else ctx->DrawIndexedInstanced(ic, inst, fi, bv, finst);
			}

		private:
			Color m_blendFactor{ 1, 1, 1, 1 };
			uint8_t m_stencilRef = 0;
			Buffer* m_ringBuffer = nullptr;
			uint32_t m_ringOffset = 0;
		};

		// ---------------------------------------------------------- swapchain

		class D3D11Swapchain final : public Swapchain
		{
		public:
			ComPtr<ID3D11Device> device;
			ComPtr<IDXGISwapChain3> swap;
			D3D11Texture back;
			SwapchainDesc desc;
			UINT flags = 0;
			bool tearingSupported = false;
			bool flipModel = true;
			ColorSpace colorSpace = ColorSpace::SRGB;
			DisplayHdrInfo hdr;
			Format format = Format::BGRA8_UNorm;

			bool CreateViews()
			{
				ComPtr<ID3D11Texture2D> tex;
				if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&tex)))) return false;
				D3D11_TEXTURE2D_DESC td{};
				tex->GetDesc(&td);
				back.resource = tex;
				back.desc.width = td.Width; back.desc.height = td.Height;
				back.desc.format = format; back.desc.usage = TextureUsage::RenderTarget;
				return SUCCEEDED(device->CreateRenderTargetView(tex.Get(), nullptr, &back.rtv));
			}

			bool Resize(uint32_t w, uint32_t h) override
			{
				back.rtv.Reset(); back.resource.Reset();
				if (FAILED(swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, flags))) return false;
				desc.width = w; desc.height = h;
				return CreateViews();
			}
			bool Present() override
			{
				const UINT interval = desc.vsync ? 1 : 0;
				const UINT pflags = (!desc.vsync && tearingSupported && desc.allowTearing) ? DXGI_PRESENT_ALLOW_TEARING : 0;
				return SUCCEEDED(swap->Present(interval, pflags));
			}
			void SetVsync(bool on) override { desc.vsync = on; }
			Texture* BackBuffer() override { return &back; }
			Format BackBufferFormat() const override { return format; }
			ColorSpace ActiveColorSpace() const override { return colorSpace; }
			DisplayHdrInfo HdrInfo() const override { return hdr; }
			uint32_t Width() const override { return back.desc.width; }
			uint32_t Height() const override { return back.desc.height; }
		};

		// ---------------------------------------------------------- device

		class D3D11DeviceImpl final : public Device
		{
		public:
			ComPtr<ID3D11Device> device;
			ComPtr<IDXGIFactory2> factory;
			ComPtr<IDXGIAdapter1> adapter;
			D3D11CommandList cmd;
			DeviceCaps caps;
			std::string lastError;

			const DeviceCaps& Caps() const override { return caps; }
			const std::string& LastError() const override { return lastError; }
			Backend GetBackend() const override { return Backend::D3D11; }

			std::unique_ptr<Swapchain> CreateSwapchain(const SwapchainDesc& d) override
			{
				auto sc = std::make_unique<D3D11Swapchain>();
				sc->device = device;
				sc->desc = d;

				ComPtr<IDXGIFactory5> f5;
				if (SUCCEEDED(factory.As(&f5)))
				{
					BOOL allow = FALSE;
					if (SUCCEEDED(f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof(allow))))
						sc->tearingSupported = allow != FALSE;
				}

				// HDR detection on the output that holds the window (fallback: first output).
				ComPtr<IDXGIOutput> output;
				ComPtr<IDXGIAdapter> ad;
				ComPtr<IDXGIDevice> dxgiDev;
				if (SUCCEEDED(device.As(&dxgiDev)) && SUCCEEDED(dxgiDev->GetAdapter(&ad)))
					ad->EnumOutputs(0, &output);
				ComPtr<IDXGIOutput6> out6;
				if (output && SUCCEEDED(output.As(&out6)))
				{
					DXGI_OUTPUT_DESC1 od{};
					if (SUCCEEDED(out6->GetDesc1(&od)))
					{
						sc->hdr.supported = od.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
						sc->hdr.minLuminance = od.MinLuminance;
						sc->hdr.maxLuminance = od.MaxLuminance;
						sc->hdr.maxFullFrameLuminance = od.MaxFullFrameLuminance;
					}
				}

				HdrMode mode = d.hdr;
				if (mode == HdrMode::Auto) mode = sc->hdr.supported ? HdrMode::ScRGB : HdrMode::Off;
				if (caps.featureLevel < FeatureLevel::Level_10_0) mode = HdrMode::Off;
				sc->format = mode == HdrMode::ScRGB ? Format::RGBA16_Float : mode == HdrMode::HDR10 ? Format::RGB10A2_UNorm : Format::BGRA8_UNorm;

				DXGI_SWAP_CHAIN_DESC1 sd{};
				sd.Width = d.width; sd.Height = d.height;
				sd.Format = ToDXGI(sc->format);
				sd.SampleDesc.Count = 1;
				sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
				sd.BufferCount = std::max(2u, d.bufferCount);
				sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
				sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
				sc->flags = sc->tearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
				sd.Flags = sc->flags;

				HWND hwnd = static_cast<HWND>(d.nativeWindow);
				ComPtr<IDXGISwapChain1> sc1;
				HRESULT hr = factory->CreateSwapChainForHwnd(device.Get(), hwnd, &sd, nullptr, nullptr, &sc1);
				if (FAILED(hr))
				{
					// FLIP_DISCARD needs Windows 10; FLIP_SEQUENTIAL works from Windows 8; 9_3 may refuse both.
					sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
					hr = factory->CreateSwapChainForHwnd(device.Get(), hwnd, &sd, nullptr, nullptr, &sc1);
				}
				if (FAILED(hr))
				{
					sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD; sd.BufferCount = 1; sd.Flags = sc->flags = 0;
					sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM; sc->format = Format::BGRA8_UNorm; mode = HdrMode::Off;
					sc->flipModel = false; sc->tearingSupported = false;
					hr = factory->CreateSwapChainForHwnd(device.Get(), hwnd, &sd, nullptr, nullptr, &sc1);
				}
				if (FAILED(hr) || FAILED(sc1.As(&sc->swap))) return nullptr;
				factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

				if (mode != HdrMode::Off)
				{
					const DXGI_COLOR_SPACE_TYPE cs = mode == HdrMode::ScRGB ? DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709 : DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
					UINT support = 0;
					if (SUCCEEDED(sc->swap->CheckColorSpaceSupport(cs, &support)) && (support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)
						&& SUCCEEDED(sc->swap->SetColorSpace1(cs)))
						sc->colorSpace = mode == HdrMode::ScRGB ? ColorSpace::ScRGB_Linear : ColorSpace::HDR10_PQ;
				}

				if (!sc->CreateViews()) return nullptr;
				cmd.backBuffer = &sc->back;
				return sc;
			}

			std::unique_ptr<Buffer> CreateBuffer(const BufferDesc& d) override
			{
				D3D11_BUFFER_DESC bd{};
				bd.ByteWidth = (d.usage & BufferUsage::Uniform) ? (d.size + 15u) & ~15u : d.size;
				bd.Usage = d.memory == MemoryUsage::Dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT;
				bd.CPUAccessFlags = d.memory == MemoryUsage::Dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
				if (d.usage & BufferUsage::Vertex) bd.BindFlags |= D3D11_BIND_VERTEX_BUFFER;
				if (d.usage & BufferUsage::Index) bd.BindFlags |= D3D11_BIND_INDEX_BUFFER;
				if (d.usage & BufferUsage::Uniform) bd.BindFlags |= D3D11_BIND_CONSTANT_BUFFER;
				if (d.usage & BufferUsage::Storage) { bd.BindFlags |= D3D11_BIND_SHADER_RESOURCE; bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED; bd.StructureByteStride = d.stride; }
				D3D11_SUBRESOURCE_DATA init{ d.initialData, 0, 0 };
				ComPtr<ID3D11Buffer> b;
				if (FAILED(device->CreateBuffer(&bd, d.initialData ? &init : nullptr, &b))) return nullptr;
				return std::make_unique<D3D11Buffer>(d, std::move(b));
			}

			std::unique_ptr<Texture> CreateTexture(const TextureDesc& d, std::span<const SubresourceData> initial) override
			{
				if (d.sampleCount != 1) return nullptr;
				auto t = std::make_unique<D3D11Texture>();
				t->desc = d;
				const bool depth = d.usage & TextureUsage::DepthStencil;
				D3D11_TEXTURE2D_DESC td{};
				td.Width = d.width; td.Height = d.height; td.MipLevels = d.mipLevels;
				td.ArraySize = d.type == TextureType::Cube ? 6 : d.layers;
				td.Format = ToDXGI(d.format);
				td.SampleDesc.Count = 1;
				td.Usage = D3D11_USAGE_DEFAULT;
				if (d.usage & TextureUsage::Sampled) td.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
				if (d.usage & TextureUsage::RenderTarget) td.BindFlags |= D3D11_BIND_RENDER_TARGET;
				if (depth) td.BindFlags |= D3D11_BIND_DEPTH_STENCIL;
				if (d.type == TextureType::Cube) td.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;

				std::vector<D3D11_SUBRESOURCE_DATA> init;
				for (const auto& s : initial) init.push_back({ s.data, s.rowPitch, s.slicePitch });
				const bool full = !init.empty() && init.size() == size_t(td.MipLevels) * td.ArraySize;

				ComPtr<ID3D11Texture2D> tex;
				if (FAILED(device->CreateTexture2D(&td, full ? init.data() : nullptr, &tex))) return nullptr;
				t->resource = tex;
				if (td.BindFlags & D3D11_BIND_SHADER_RESOURCE) device->CreateShaderResourceView(tex.Get(), nullptr, &t->srv);
				if (td.BindFlags & D3D11_BIND_RENDER_TARGET) device->CreateRenderTargetView(tex.Get(), nullptr, &t->rtv);
				if (depth) device->CreateDepthStencilView(tex.Get(), nullptr, &t->dsv);
				return t;
			}

			std::unique_ptr<Sampler> CreateSampler(const SamplerDesc& d) override
			{
				D3D11_SAMPLER_DESC sd{};
				if (d.minFilter == Filter::Anisotropic || d.magFilter == Filter::Anisotropic) sd.Filter = D3D11_FILTER_ANISOTROPIC;
				else
				{
					const int idx = (d.minFilter == Filter::Linear ? 0x10 : 0) | (d.magFilter == Filter::Linear ? 0x4 : 0) | (d.mipFilter == Filter::Linear ? 0x1 : 0);
					sd.Filter = D3D11_FILTER(idx);
				}
				sd.AddressU = ToD3D(d.u); sd.AddressV = ToD3D(d.v); sd.AddressW = ToD3D(d.w);
				sd.MipLODBias = d.mipLodBias;
				sd.MaxAnisotropy = std::clamp<UINT>(d.maxAnisotropy, 1, caps.featureLevel <= FeatureLevel::Level_9_3 ? 2 : 16);
				sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
				memcpy(sd.BorderColor, &d.border.r, sizeof(float) * 4);
				sd.MinLOD = 0; sd.MaxLOD = D3D11_FLOAT32_MAX;
				auto s = std::make_unique<D3D11Sampler>();
				if (FAILED(device->CreateSamplerState(&sd, &s->state))) return nullptr;
				return s;
			}

			std::unique_ptr<Pipeline> CreatePipeline(const PipelineDesc&) override
			{
				return nullptr; // uber-shader and state cache: not yet implemented
			}
			bool SupportsSampleCount(Format, uint8_t samples) const override { return samples == 1; }

			CommandList& BeginFrame() override { return cmd; }
			void EndFrame() override {}
		};
	}

	std::unique_ptr<Device> CreateD3D11Device(const DeviceDesc& desc, std::string* error)
	{
		auto dev = std::make_unique<D3D11DeviceImpl>();

		// Fallback list clamped to the requested range.
		std::vector<D3D_FEATURE_LEVEL> levels;
		for (auto l : kLevels)
			if (l <= ToD3D(desc.maxFeatureLevel) && l >= ToD3D(desc.minFeatureLevel)) levels.push_back(l);
		if (levels.empty()) { if (error) *error = "empty feature level range"; return nullptr; }

		UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
		if (desc.debug) flags |= D3D11_CREATE_DEVICE_DEBUG;

		auto tryCreate = [&](D3D_DRIVER_TYPE type, UINT f) -> HRESULT
		{
			D3D_FEATURE_LEVEL got{};
			ComPtr<ID3D11DeviceContext> ctx;
			HRESULT hr = D3D11CreateDevice(nullptr, type, nullptr, f, levels.data(), UINT(levels.size()), D3D11_SDK_VERSION, &dev->device, &got, &ctx);
			if (hr == E_INVALIDARG && levels.front() == D3D_FEATURE_LEVEL_11_1) // pre-11.1 runtime
				hr = D3D11CreateDevice(nullptr, type, nullptr, f, levels.data() + 1, UINT(levels.size() - 1), D3D11_SDK_VERSION, &dev->device, &got, &ctx);
			if (SUCCEEDED(hr)) { dev->caps.featureLevel = FromD3D(got); dev->cmd.ctx = ctx; }
			return hr;
		};
		auto tryAll = [&](D3D_DRIVER_TYPE type) -> HRESULT
		{
			HRESULT hr = tryCreate(type, flags);
			if (FAILED(hr) && (flags & D3D11_CREATE_DEVICE_DEBUG)) hr = tryCreate(type, flags & ~D3D11_CREATE_DEVICE_DEBUG); // SDK layers missing
			return hr;
		};

		HRESULT hr = E_FAIL;
		if (!desc.software) hr = tryAll(D3D_DRIVER_TYPE_HARDWARE);
		if (FAILED(hr)) { hr = tryAll(D3D_DRIVER_TYPE_WARP); dev->caps.software = SUCCEEDED(hr); }
		if (FAILED(hr)) { if (error) *error = "D3D11CreateDevice failed (hr=" + std::to_string(unsigned(hr)) + ")"; return nullptr; }

		ComPtr<IDXGIDevice> dxgiDev;
		ComPtr<IDXGIAdapter> ad;
		if (FAILED(dev->device.As(&dxgiDev)) || FAILED(dxgiDev->GetAdapter(&ad)) || FAILED(ad.As(&dev->adapter))
			|| FAILED(dev->adapter->GetParent(IID_PPV_ARGS(&dev->factory))))
		{
			if (error) *error = "DXGI 1.2 factory not available";
			return nullptr;
		}
		DXGI_ADAPTER_DESC1 ad1{};
		if (SUCCEEDED(dev->adapter->GetDesc1(&ad1)))
		{
			dev->caps.adapterName = Narrow(ad1.Description);
			dev->caps.dedicatedVideoMemory = ad1.DedicatedVideoMemory;
			if (ad1.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) dev->caps.software = true;
		}

		const FeatureLevel fl = dev->caps.featureLevel;
		dev->caps.maxTextureSize = fl >= FeatureLevel::Level_11_0 ? 16384 : fl >= FeatureLevel::Level_10_0 ? 8192 : 4096;
		dev->caps.instancing = fl >= FeatureLevel::Level_9_3;
		dev->caps.computeShaders = fl >= FeatureLevel::Level_11_0;
		dev->caps.depthTextureSampling = fl >= FeatureLevel::Level_10_0;
		dev->caps.bcTextures = true;
		dev->caps.apiName = "direct3d11";
		return dev;
	}
}
