// SPDX-License-Identifier: MIT
// D3D9Bridge.cpp - Direct3D 9 on the RHI (SDL3 GPU: D3D12, Vulkan, Metal).
// See D3D9Bridge.h. Frame model: the client draws into an own back buffer
// texture (like the DX9 back buffer, so it can be read back and compared);
// Present copies it onto the SDL swapchain with one quad and submits.
#ifdef _WIN32
#include <windows.h>
#endif
#include <d3d9.h>
#include "D3D9Bridge.h"
#include "D3D9Stubs.h"
#include "../RHI.h"
#include "../ff/FFTranslator.h"
#ifndef _WIN32
#include <FullscreenLayout.h>
#endif
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace m2d3d9
{
	using namespace rhi;
	namespace dx9 = rhi::dx9;
	namespace ff = rhi::ff;

	static_assert(sizeof(D3DMATERIAL9) == sizeof(dx9::Material) && sizeof(D3DLIGHT9) == sizeof(dx9::Light));

	namespace
	{
		Api ApiFromEnv();
		void (*g_log)(const char*) = nullptr;

		void Log(const char* fmt, ...)
		{
			char buf[512];
			va_list ap; va_start(ap, fmt); std::vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
			if (g_log) g_log(buf); else SDL_Log("%s", buf);
		}

		// things the bridge does not do yet: logged on first use
		enum Missing : uint32_t
		{
			M_SHADER = 1, M_STRIDE = 2, M_FVF = 4, M_RECTCLEAR = 8, M_RING = 16, M_FORMAT = 32,
			M_MRT = 64, M_STREAM = 128, M_BOUNDS = 256,
		};
		uint32_t g_missing = 0;
		void Once(Missing m, const char* what)
		{
			if (g_missing & m) return;
			g_missing |= m;
			Log("d3d9bridge: not supported yet: %s", what);
		}

		template<class Base>
		class Ref : public Base
		{
		public:
			STDMETHOD(QueryInterface)(REFIID, void** out) override { if (out) *out = nullptr; return E_NOINTERFACE; }
			STDMETHOD_(ULONG, AddRef)() override { return ++m_ref; }
			STDMETHOD_(ULONG, Release)() override { const ULONG r = --m_ref; if (r == 0) delete this; return r; }
		protected:
			ULONG m_ref = 1;
		};

		template<class T> void Set(T*& slot, T* value)
		{
			if (slot == value) return;
			if (value) value->AddRef();
			if (slot) slot->Release();
			slot = value;
		}

		// ----- formats: CPU layout of the D3D9 format and what the GPU gets
		enum Conv : uint8_t { C_NONE, C_X8, C_A4, C_565, C_1555, C_X555, C_A8, C_L8, C_A8L8, C_ABGR };
		struct Fmt { uint8_t bpp = 0; uint8_t block = 0; Conv conv = C_NONE; Format gpu = Format::Unknown; };

		bool GetFmt(D3DFORMAT f, Fmt& o)
		{
			switch (f)
			{
			case D3DFMT_A8R8G8B8: o = { 4, 0, C_NONE, Format::BGRA8_UNorm }; return true;
			case D3DFMT_X8R8G8B8: o = { 4, 0, C_X8, Format::BGRA8_UNorm }; return true;
			case D3DFMT_A8B8G8R8: o = { 4, 0, C_ABGR, Format::BGRA8_UNorm }; return true;
			case D3DFMT_A4R4G4B4: o = { 2, 0, C_A4, Format::BGRA8_UNorm }; return true;
			case D3DFMT_R5G6B5: o = { 2, 0, C_565, Format::BGRA8_UNorm }; return true;
			case D3DFMT_A1R5G5B5: o = { 2, 0, C_1555, Format::BGRA8_UNorm }; return true;
			case D3DFMT_X1R5G5B5: o = { 2, 0, C_X555, Format::BGRA8_UNorm }; return true;
			case D3DFMT_A8: o = { 1, 0, C_A8, Format::BGRA8_UNorm }; return true;
			case D3DFMT_L8: o = { 1, 0, C_L8, Format::BGRA8_UNorm }; return true;
			case D3DFMT_A8L8: o = { 2, 0, C_A8L8, Format::BGRA8_UNorm }; return true;
			case D3DFMT_DXT1: o = { 0, 8, C_NONE, Format::BC1_UNorm }; return true;
			case D3DFMT_DXT2: case D3DFMT_DXT3: o = { 0, 16, C_NONE, Format::BC2_UNorm }; return true;
			case D3DFMT_DXT4: case D3DFMT_DXT5: o = { 0, 16, C_NONE, Format::BC3_UNorm }; return true;
			default: return false;
			}
		}

		bool IsDepthFormat(D3DFORMAT f)
		{
			return f == D3DFMT_D16 || f == D3DFMT_D24S8 || f == D3DFMT_D24X8 || f == D3DFMT_D32 || f == D3DFMT_D24X4S4 || f == D3DFMT_D15S1;
		}

		uint8_t Expand5(uint32_t v) { return uint8_t((v * 527 + 23) >> 6); }
		uint8_t Expand6(uint32_t v) { return uint8_t((v * 259 + 33) >> 6); }

		// one level to B8G8R8A8 rows of w * 4 bytes
		void Convert(const uint8_t* src, uint32_t pitch, uint32_t w, uint32_t h, Conv c, std::vector<uint8_t>& out)
		{
			out.resize(size_t(w) * h * 4);
			for (uint32_t y = 0; y < h; ++y)
			{
				const uint8_t* s = src + size_t(y) * pitch;
				uint8_t* d = out.data() + size_t(y) * w * 4;
				for (uint32_t x = 0; x < w; ++x, d += 4)
				{
					uint32_t v16 = 0;
					switch (c)
					{
					case C_X8: std::memcpy(d, s + x * 4, 3); d[3] = 255; break;
					case C_ABGR: d[0] = s[x * 4 + 2]; d[1] = s[x * 4 + 1]; d[2] = s[x * 4]; d[3] = s[x * 4 + 3]; break;
					case C_A4:
						std::memcpy(&v16, s + x * 2, 2);
						d[0] = uint8_t((v16 & 0xF) * 17); d[1] = uint8_t(((v16 >> 4) & 0xF) * 17);
						d[2] = uint8_t(((v16 >> 8) & 0xF) * 17); d[3] = uint8_t(((v16 >> 12) & 0xF) * 17);
						break;
					case C_565:
						std::memcpy(&v16, s + x * 2, 2);
						d[0] = Expand5(v16 & 31); d[1] = Expand6((v16 >> 5) & 63); d[2] = Expand5((v16 >> 11) & 31); d[3] = 255;
						break;
					case C_1555: case C_X555:
						std::memcpy(&v16, s + x * 2, 2);
						d[0] = Expand5(v16 & 31); d[1] = Expand5((v16 >> 5) & 31); d[2] = Expand5((v16 >> 10) & 31);
						d[3] = c == C_X555 || (v16 & 0x8000) ? 255 : 0;
						break;
					case C_A8: d[0] = d[1] = d[2] = 0; d[3] = s[x]; break;
					case C_L8: d[0] = d[1] = d[2] = s[x]; d[3] = 255; break;
					case C_A8L8: d[0] = d[1] = d[2] = s[x * 2]; d[3] = s[x * 2 + 1]; break;
					default: std::memcpy(d, s + x * 4, 4); break;
					}
				}
			}
		}

		Color ToColor(D3DCOLOR c)
		{
			return { ((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f, ((c >> 24) & 0xFF) / 255.0f };
		}

		template<class T> void ExpandFanIndices(const T* src, uint32_t prims, std::vector<uint8_t>& out)
		{
			out.resize(size_t(prims) * 3 * sizeof(T));
			T* d = reinterpret_cast<T*>(out.data());
			for (uint32_t i = 0; i < prims; ++i) { d[i * 3] = src[0]; d[i * 3 + 1] = src[i + 1]; d[i * 3 + 2] = src[i + 2]; }
		}

		void ExpandFanVertices(const uint8_t* src, uint32_t stride, uint32_t prims, std::vector<uint8_t>& out)
		{
			out.resize(size_t(prims) * 3 * stride);
			uint8_t* d = out.data();
			for (uint32_t i = 0; i < prims; ++i)
			{
				std::memcpy(d, src, stride); d += stride;
				std::memcpy(d, src + size_t(i + 1) * stride, stride); d += stride;
				std::memcpy(d, src + size_t(i + 2) * stride, stride); d += stride;
			}
		}

		bool WriteBmp(const char* path, const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h)
		{
			FILE* f = std::fopen(path, "wb");
			if (!f) return false;
			const uint32_t row = (w * 3 + 3) & ~3u, size = 54 + row * h;
			uint8_t hdr[54]{ 'B', 'M' };
			auto put = [&](int at, uint32_t v) { std::memcpy(hdr + at, &v, 4); };
			put(2, size); put(10, 54); put(14, 40); put(18, w); put(22, h);
			hdr[26] = 1; hdr[28] = 24; put(34, row * h);
			std::fwrite(hdr, 1, 54, f);
			std::vector<uint8_t> line(row, 0);
			for (uint32_t y = h; y-- > 0;)
			{
				const uint8_t* s = rgba.data() + size_t(y) * w * 4;
				for (uint32_t x = 0; x < w; ++x) { line[x * 3] = s[x * 4 + 2]; line[x * 3 + 1] = s[x * 4 + 1]; line[x * 3 + 2] = s[x * 4]; }
				std::fwrite(line.data(), 1, row, f);
			}
			std::fclose(f);
			return true;
		}
	}

	class Device9;
	namespace
	{
		float g_renderScale = 1.0f, g_sharpen = 0.0f;   // SetWorldScaling
		bool g_easu = true;                              // SetWorldUpscaler
		Device9* g_liveDevice = nullptr;                 // BeginWorld/EndWorld: only for this bridge's device
	}
	class Texture9;

	// ======================================================================
	// Surface: a texture level, the back buffer, a depth buffer or CPU memory
	class Surface9 final : public Ref<Stub_IDirect3DSurface9>
	{
	public:
		enum class Kind { TexLevel, Back, Depth, AutoDepth, Plain };

		Surface9(Device9* dev, Kind kind, UINT w, UINT h, D3DFORMAT fmt, D3DPOOL pool, Texture9* parent = nullptr, UINT level = 0);
		~Surface9() override;

		STDMETHOD_(ULONG, AddRef)() override;
		STDMETHOD_(ULONG, Release)() override;
		STDMETHOD(GetDevice)(IDirect3DDevice9** out) override;
		STDMETHOD_(D3DRESOURCETYPE, GetType)() override { return D3DRTYPE_SURFACE; }
		STDMETHOD(GetContainer)(REFIID, void** out) override;
		STDMETHOD(GetDesc)(D3DSURFACE_DESC* d) override;
		STDMETHOD(LockRect)(D3DLOCKED_RECT* lr, const RECT* r, DWORD flags) override;
		STDMETHOD(UnlockRect)() override;

		Kind GetKind() const { return m_kind; }
		UINT Width() const { return m_w; }
		UINT Height() const { return m_h; }
		D3DFORMAT Format() const { return m_fmt; }
		rhi::Texture* ColorTarget();     // nullptr: not a color target
		rhi::Texture* DepthTarget();     // nullptr: not a depth target

	private:
		Device9* m_dev;
		Kind m_kind;
		UINT m_w, m_h;
		D3DFORMAT m_fmt;
		D3DPOOL m_pool;
		Texture9* m_parent;
		UINT m_level;
		std::vector<uint8_t> m_mem;      // Plain
		std::unique_ptr<rhi::Texture> m_depth;
	};

	// ======================================================================
	class Texture9 final : public Ref<Stub_IDirect3DTexture9>
	{
	public:
		Texture9(Device9* dev, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, const Fmt& info);
		~Texture9() override;
		bool Init();

		STDMETHOD(GetDevice)(IDirect3DDevice9** out) override;
		STDMETHOD_(D3DRESOURCETYPE, GetType)() override { return D3DRTYPE_TEXTURE; }
		STDMETHOD_(DWORD, GetLevelCount)() override { return DWORD(m_levels.size()); }
		STDMETHOD_(DWORD, SetLOD)(DWORD v) override { const DWORD o = m_lod; m_lod = v; return o; }
		STDMETHOD_(DWORD, GetLOD)() override { return m_lod; }
		STDMETHOD_(DWORD, SetPriority)(DWORD) override { return 0; }
		STDMETHOD_(void, PreLoad)() override {}
		STDMETHOD_(void, GenerateMipSubLevels)() override {}
		STDMETHOD(SetAutoGenFilterType)(D3DTEXTUREFILTERTYPE) override { return D3D_OK; }
		STDMETHOD(GetLevelDesc)(UINT level, D3DSURFACE_DESC* d) override;
		STDMETHOD(GetSurfaceLevel)(UINT level, IDirect3DSurface9** out) override;
		STDMETHOD(LockRect)(UINT level, D3DLOCKED_RECT* lr, const RECT* r, DWORD flags) override;
		STDMETHOD(UnlockRect)(UINT) override { return D3D_OK; }
		STDMETHOD(AddDirtyRect)(const RECT*) override { for (auto& l : m_levels) l.dirty = true; return D3D_OK; }

		rhi::Texture* Gpu() const { return m_gpu.get(); }
		rhi::Texture* Resolve(CommandList& cmd);   // uploads dirty levels

	private:
		struct Level { UINT w, h, pitch, rows; std::vector<uint8_t> mem; bool dirty = false; };
		Device9* m_dev;
		DWORD m_usage;
		D3DFORMAT m_fmt;
		D3DPOOL m_pool;
		Fmt m_info;
		DWORD m_lod = 0;
		std::vector<Level> m_levels;
		std::vector<Surface9*> m_surfaces;
		std::unique_ptr<rhi::Texture> m_gpu;
		std::vector<uint8_t> m_conv;
	};

	// ======================================================================
	class VertexBuffer9 final : public Ref<Stub_IDirect3DVertexBuffer9>
	{
	public:
		VertexBuffer9(IDirect3DDevice9* dev, UINT size, DWORD usage, DWORD fvf, D3DPOOL pool) : m_dev(dev), m_mem(size)
		{ m_desc = { D3DFMT_VERTEXDATA, D3DRTYPE_VERTEXBUFFER, usage, pool, size, fvf }; m_dev->AddRef(); }
		~VertexBuffer9() override { m_dev->Release(); }
		STDMETHOD(GetDevice)(IDirect3DDevice9** out) override { m_dev->AddRef(); *out = m_dev; return D3D_OK; }
		STDMETHOD_(D3DRESOURCETYPE, GetType)() override { return D3DRTYPE_VERTEXBUFFER; }
		STDMETHOD(Lock)(UINT offset, UINT, void** out, DWORD) override
		{
			if (!out || offset > m_mem.size()) return D3DERR_INVALIDCALL;
			*out = m_mem.data() + offset; return D3D_OK;
		}
		STDMETHOD(Unlock)() override { return D3D_OK; }
		STDMETHOD(GetDesc)(D3DVERTEXBUFFER_DESC* d) override { if (!d) return D3DERR_INVALIDCALL; *d = m_desc; return D3D_OK; }
		const std::vector<uint8_t>& Mem() const { return m_mem; }
	private:
		IDirect3DDevice9* m_dev;
		std::vector<uint8_t> m_mem;
		D3DVERTEXBUFFER_DESC m_desc;
	};

	class IndexBuffer9 final : public Ref<Stub_IDirect3DIndexBuffer9>
	{
	public:
		IndexBuffer9(IDirect3DDevice9* dev, UINT size, DWORD usage, D3DFORMAT fmt, D3DPOOL pool) : m_dev(dev), m_mem(size)
		{ m_desc = { fmt, D3DRTYPE_INDEXBUFFER, usage, pool, size }; m_dev->AddRef(); }
		~IndexBuffer9() override { m_dev->Release(); }
		STDMETHOD(GetDevice)(IDirect3DDevice9** out) override { m_dev->AddRef(); *out = m_dev; return D3D_OK; }
		STDMETHOD_(D3DRESOURCETYPE, GetType)() override { return D3DRTYPE_INDEXBUFFER; }
		STDMETHOD(Lock)(UINT offset, UINT, void** out, DWORD) override
		{
			if (!out || offset > m_mem.size()) return D3DERR_INVALIDCALL;
			*out = m_mem.data() + offset; return D3D_OK;
		}
		STDMETHOD(Unlock)() override { return D3D_OK; }
		STDMETHOD(GetDesc)(D3DINDEXBUFFER_DESC* d) override { if (!d) return D3DERR_INVALIDCALL; *d = m_desc; return D3D_OK; }
		const std::vector<uint8_t>& Mem() const { return m_mem; }
		UINT IndexSize() const { return m_desc.Format == D3DFMT_INDEX32 ? 4 : 2; }
	private:
		IDirect3DDevice9* m_dev;
		std::vector<uint8_t> m_mem;
		D3DINDEXBUFFER_DESC m_desc;
	};

	// shaders and declarations: accepted, drawing with them is not done yet
	class VertexShader9 final : public Ref<Stub_IDirect3DVertexShader9> {};
	class PixelShader9 final : public Ref<Stub_IDirect3DPixelShader9> {};
	class VertexDecl9 final : public Ref<Stub_IDirect3DVertexDeclaration9> {};

	// ======================================================================
	class Direct3D9 final : public Ref<Stub_IDirect3D9Ex>
	{
	public:
		STDMETHOD_(UINT, GetAdapterCount)() override { return 1; }
		STDMETHOD(GetAdapterIdentifier)(UINT adapter, DWORD, D3DADAPTER_IDENTIFIER9* id) override;
		STDMETHOD_(UINT, GetAdapterModeCount)(UINT adapter, D3DFORMAT fmt) override;
		STDMETHOD(EnumAdapterModes)(UINT adapter, D3DFORMAT fmt, UINT mode, D3DDISPLAYMODE* out) override;
		STDMETHOD(GetAdapterDisplayMode)(UINT adapter, D3DDISPLAYMODE* out) override;
		STDMETHOD(CheckDeviceType)(UINT adapter, D3DDEVTYPE type, D3DFORMAT, D3DFORMAT, BOOL) override
		{ return adapter == 0 && type == D3DDEVTYPE_HAL ? D3D_OK : D3DERR_NOTAVAILABLE; }
		STDMETHOD(CheckDeviceFormat)(UINT adapter, D3DDEVTYPE type, D3DFORMAT, DWORD usage, D3DRESOURCETYPE, D3DFORMAT fmt) override;
		STDMETHOD(CheckDeviceMultiSampleType)(UINT adapter, D3DDEVTYPE type, D3DFORMAT format, BOOL, D3DMULTISAMPLE_TYPE ms, DWORD* quality) override;
		STDMETHOD(CheckDepthStencilMatch)(UINT, D3DDEVTYPE type, D3DFORMAT, D3DFORMAT, D3DFORMAT) override
		{ return type == D3DDEVTYPE_HAL ? D3D_OK : D3DERR_NOTAVAILABLE; }
		STDMETHOD(CheckDeviceFormatConversion)(UINT, D3DDEVTYPE, D3DFORMAT, D3DFORMAT) override { return D3D_OK; }
		STDMETHOD(GetDeviceCaps)(UINT adapter, D3DDEVTYPE type, D3DCAPS9* caps) override;
		STDMETHOD_(HMONITOR, GetAdapterMonitor)(UINT) override { return nullptr; }
		STDMETHOD(CreateDevice)(UINT adapter, D3DDEVTYPE type, HWND focus, DWORD behavior, D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) override;
		STDMETHOD_(UINT, GetAdapterModeCountEx)(UINT adapter, const D3DDISPLAYMODEFILTER* filter) override;
		STDMETHOD(EnumAdapterModesEx)(UINT adapter, const D3DDISPLAYMODEFILTER* filter, UINT mode, D3DDISPLAYMODEEX* out) override;
		STDMETHOD(GetAdapterDisplayModeEx)(UINT adapter, D3DDISPLAYMODEEX* out, D3DDISPLAYROTATION* rot) override;
		STDMETHOD(CreateDeviceEx)(UINT adapter, D3DDEVTYPE type, HWND focus, DWORD behavior, D3DPRESENT_PARAMETERS* pp,
			D3DDISPLAYMODEEX* mode, IDirect3DDevice9Ex** out) override;
		STDMETHOD(GetAdapterLUID)(UINT, LUID* luid) override { if (luid) std::memset(luid, 0, sizeof(*luid)); return D3D_OK; }

		static void FillCaps(D3DCAPS9& c, const DeviceCaps* rc);

	private:
		struct Mode { UINT w, h, hz; };
		const std::vector<Mode>& Modes();
		std::vector<Mode> m_modes;
		int m_msaaColorMask = -1, m_msaaDepthMask = 0;
	};

	// ======================================================================
	class Device9 final : public Ref<Stub_IDirect3DDevice9Ex>
	{
	public:
		explicit Device9(Direct3D9* d3d) : m_d3d(d3d) { m_d3d->AddRef(); }
		~Device9() override;
		bool Init(HWND window, DWORD behavior, const D3DPRESENT_PARAMETERS& pp);

		// --- device
		STDMETHOD(TestCooperativeLevel)() override { return D3D_OK; }
		STDMETHOD_(UINT, GetAvailableTextureMem)() override;
		STDMETHOD(EvictManagedResources)() override { return D3D_OK; }
		STDMETHOD(GetDirect3D)(IDirect3D9** out) override { m_d3d->AddRef(); *out = m_d3d; return D3D_OK; }
		STDMETHOD(GetDeviceCaps)(D3DCAPS9* caps) override { if (!caps) return D3DERR_INVALIDCALL; *caps = m_caps; return D3D_OK; }
		STDMETHOD(GetDisplayMode)(UINT, D3DDISPLAYMODE* m) override { return m_d3d->GetAdapterDisplayMode(0, m); }
		STDMETHOD(GetCreationParameters)(D3DDEVICE_CREATION_PARAMETERS* p) override
		{ if (!p) return D3DERR_INVALIDCALL; *p = { 0, D3DDEVTYPE_HAL, m_hwnd, m_behavior }; return D3D_OK; }
		STDMETHOD(Reset)(D3DPRESENT_PARAMETERS* pp) override { return ResetEx(pp, nullptr); }
		STDMETHOD(Present)(const RECT*, const RECT*, HWND, const RGNDATA*) override { return PresentEx(nullptr, nullptr, nullptr, nullptr, 0); }
		STDMETHOD(GetBackBuffer)(UINT, UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface9** out) override
		{ if (!out) return D3DERR_INVALIDCALL; m_back->AddRef(); *out = m_back; return D3D_OK; }
		STDMETHOD_(void, SetGammaRamp)(UINT, DWORD, const D3DGAMMARAMP*) override {}
		STDMETHOD(BeginScene)() override { return D3D_OK; }
		STDMETHOD(EndScene)() override { return D3D_OK; }
		STDMETHOD(SetSoftwareVertexProcessing)(BOOL) override { return D3D_OK; }
		STDMETHOD(ValidateDevice)(DWORD* passes) override { if (passes) *passes = 1; return D3D_OK; }
		STDMETHOD(PresentEx)(const RECT*, const RECT*, HWND, const RGNDATA*, DWORD) override;
		STDMETHOD(SetMaximumFrameLatency)(UINT) override { return D3D_OK; }
		STDMETHOD(GetMaximumFrameLatency)(UINT* n) override { if (n) *n = 2; return D3D_OK; }
		STDMETHOD(CheckDeviceState)(HWND) override { return D3D_OK; }
		STDMETHOD(ResetEx)(D3DPRESENT_PARAMETERS* pp, D3DDISPLAYMODEEX*) override;

		// --- resources
		STDMETHOD(CreateTexture)(UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, IDirect3DTexture9** out, HANDLE*) override;
		STDMETHOD(CreateVertexBuffer)(UINT len, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer9** out, HANDLE*) override
		{ if (!out || !len) return D3DERR_INVALIDCALL; *out = new VertexBuffer9(this, len, usage, fvf, pool); return D3D_OK; }
		STDMETHOD(CreateIndexBuffer)(UINT len, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, IDirect3DIndexBuffer9** out, HANDLE*) override
		{ if (!out || !len) return D3DERR_INVALIDCALL; *out = new IndexBuffer9(this, len, usage, fmt, pool); return D3D_OK; }
		STDMETHOD(CreateDepthStencilSurface)(UINT w, UINT h, D3DFORMAT fmt, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9** out, HANDLE*) override
		{ if (!out) return D3DERR_INVALIDCALL; *out = new Surface9(this, Surface9::Kind::Depth, w, h, fmt, D3DPOOL_DEFAULT); return D3D_OK; }
		STDMETHOD(CreateOffscreenPlainSurface)(UINT w, UINT h, D3DFORMAT fmt, D3DPOOL pool, IDirect3DSurface9** out, HANDLE*) override;
		STDMETHOD(CreateVertexDeclaration)(const D3DVERTEXELEMENT9*, IDirect3DVertexDeclaration9** out) override
		{ if (!out) return D3DERR_INVALIDCALL; *out = new VertexDecl9; return D3D_OK; }
		STDMETHOD(CreateVertexShader)(const DWORD*, IDirect3DVertexShader9** out) override
		{ if (!out) return D3DERR_INVALIDCALL; *out = new VertexShader9; return D3D_OK; }
		STDMETHOD(CreatePixelShader)(const DWORD*, IDirect3DPixelShader9** out) override
		{ if (!out) return D3DERR_INVALIDCALL; *out = new PixelShader9; return D3D_OK; }
		STDMETHOD(GetRenderTargetData)(IDirect3DSurface9* rt, IDirect3DSurface9* dst) override;

		// --- targets
		STDMETHOD(SetRenderTarget)(DWORD index, IDirect3DSurface9* s) override;
		STDMETHOD(GetRenderTarget)(DWORD index, IDirect3DSurface9** out) override;
		STDMETHOD(SetDepthStencilSurface)(IDirect3DSurface9* s) override;
		STDMETHOD(GetDepthStencilSurface)(IDirect3DSurface9** out) override;
		STDMETHOD(Clear)(DWORD count, const D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil) override;
		STDMETHOD(SetViewport)(const D3DVIEWPORT9* vp) override;
		STDMETHOD(GetViewport)(D3DVIEWPORT9* vp) override { if (!vp) return D3DERR_INVALIDCALL; *vp = m_vp; return D3D_OK; }
		STDMETHOD(SetScissorRect)(const RECT* r) override;
		STDMETHOD(GetScissorRect)(RECT* r) override { if (!r) return D3DERR_INVALIDCALL; *r = m_scissor; return D3D_OK; }

		// --- fixed-function state
		STDMETHOD(SetTransform)(D3DTRANSFORMSTATETYPE t, const D3DMATRIX* m) override;
		STDMETHOD(GetTransform)(D3DTRANSFORMSTATETYPE t, D3DMATRIX* m) override;
		STDMETHOD(SetMaterial)(const D3DMATERIAL9* m) override
		{ if (!m) return D3DERR_INVALIDCALL; m_tr.SetMaterial(*reinterpret_cast<const dx9::Material*>(m)); return D3D_OK; }
		STDMETHOD(SetLight)(DWORD i, const D3DLIGHT9* l) override
		{ if (!l) return D3DERR_INVALIDCALL; m_tr.SetLight(i, *reinterpret_cast<const dx9::Light*>(l)); return D3D_OK; }
		STDMETHOD(LightEnable)(DWORD i, BOOL on) override { m_tr.LightEnable(i, on != FALSE); return D3D_OK; }
		STDMETHOD(SetRenderState)(D3DRENDERSTATETYPE s, DWORD v) override { if (m_trace) std::fprintf(m_trace, "rs %u=%lx\n", unsigned(s), (unsigned long)v); m_tr.SetRenderState(s, v); return D3D_OK; }
		STDMETHOD(GetRenderState)(D3DRENDERSTATETYPE s, DWORD* v) override { if (!v) return D3DERR_INVALIDCALL; *v = m_tr.RenderState(s); return D3D_OK; }
		STDMETHOD(SetTextureStageState)(DWORD st, D3DTEXTURESTAGESTATETYPE t, DWORD v) override
		{ if (m_trace) std::fprintf(m_trace, "tss %lu.%u=%lx\n", (unsigned long)st, unsigned(t), (unsigned long)v); if (st < 2 && t < 32) m_tss[st][t] = v; m_tr.SetTextureStageState(st, t, v); return D3D_OK; }
		STDMETHOD(SetSamplerState)(DWORD st, D3DSAMPLERSTATETYPE t, DWORD v) override
		{ if (st < 2 && t < 16) m_samp[st][t] = v; m_tr.SetSamplerState(st, t, v); return D3D_OK; }
		STDMETHOD(SetTexture)(DWORD stage, IDirect3DBaseTexture9* t) override;
		STDMETHOD(GetTexture)(DWORD stage, IDirect3DBaseTexture9** out) override;
		STDMETHOD(SetFVF)(DWORD fvf) override { m_fvf = fvf; m_tr.SetFVF(fvf); return D3D_OK; }
		STDMETHOD(GetFVF)(DWORD* fvf) override { if (!fvf) return D3DERR_INVALIDCALL; *fvf = m_fvf; return D3D_OK; }
		STDMETHOD(SetVertexDeclaration)(IDirect3DVertexDeclaration9*) override { return D3D_OK; }
		STDMETHOD(SetVertexShader)(IDirect3DVertexShader9* s) override { m_vs = s != nullptr; return D3D_OK; }
		STDMETHOD(SetPixelShader)(IDirect3DPixelShader9* s) override { m_ps = s != nullptr; return D3D_OK; }
		STDMETHOD(SetVertexShaderConstantF)(UINT, const float*, UINT) override { return D3D_OK; }
		STDMETHOD(SetPixelShaderConstantF)(UINT, const float*, UINT) override { return D3D_OK; }
		STDMETHOD(SetStreamSource)(UINT stream, IDirect3DVertexBuffer9* vb, UINT offset, UINT stride) override;
		STDMETHOD(SetIndices)(IDirect3DIndexBuffer9* ib) override { Set(m_ib, static_cast<IndexBuffer9*>(ib)); return D3D_OK; }

		// --- draws
		STDMETHOD(DrawPrimitive)(D3DPRIMITIVETYPE pt, UINT start, UINT prims) override;
		STDMETHOD(DrawIndexedPrimitive)(D3DPRIMITIVETYPE pt, INT base, UINT minIndex, UINT numVertices, UINT startIndex, UINT prims) override;
		STDMETHOD(DrawPrimitiveUP)(D3DPRIMITIVETYPE pt, UINT prims, const void* data, UINT stride) override;
		STDMETHOD(DrawIndexedPrimitiveUP)(D3DPRIMITIVETYPE pt, UINT minIndex, UINT numVertices, UINT prims,
			const void* indices, D3DFORMAT fmt, const void* data, UINT stride) override;

		// --- used by resources
		rhi::Device& Rhi() { return *m_dev; }
		void Bury(std::unique_ptr<rhi::Texture> t) { if (t) m_graveyard.push_back(std::move(t)); }
		// while the world is drawn at reduced resolution (BeginWorld), the
		// device back buffer and its depth are the scene targets
		rhi::Texture* AutoDepth() { return m_scene ? m_sceneDepth.get() : m_depthTex.get(); }
		rhi::Texture* BackTexture() { return ActiveBack(); }

		// m2mp: resolution scaling and sharpening of the 3D world (D3D9Bridge.h)
		void BeginWorld();
		void EndWorld();

		// m2mp: sun shadows (D3D9Bridge.h)
		bool ShadowSupported();
		bool BeginShadowCascade(int cascade, uint32_t size);
		void EndShadowCascade();
		void SetShadowReceiver(const ShadowParams* p);
		void SetShadowReceive(bool on) { m_shadowReceive = on; }
		float GpuFrameMs() { return m_dev ? m_dev->GpuFrameMs() : -1.0f; }

	private:
		CommandList& Cmd() { if (!m_cmd) m_cmd = &m_dev->BeginFrame(); return *m_cmd; }
		void EnsurePass();
		void EndPass() { if (m_inPass) { m_cmd->EndRenderPass(); m_inPass = false; } }
		// a pending Clear belongs to the current targets: run it before they change
		void FlushClear() { if (m_clear) EnsurePass(); EndPass(); }
		bool CreateTargets();
		void WindowSize(D3DPRESENT_PARAMETERS& pp);
		void PixelSize(UINT& w, UINT& h) const;
		rhi::Viewport GpuViewport() const;
		rhi::Rect GpuScissor() const;
		void FullViewport(UINT w, UINT h);
		// kind: 0 uber-shader, 1 sun shadow receiver, 2 shadow caster
		Pipeline* GetPipeline(ff::FFTranslator& tr, uint32_t primType, uint8_t samples = 1, int kind = 0);
		bool PrepareShadowCaster(D3DPRIMITIVETYPE pt, UINT stride);
		void BeginShadowPass(bool clear);
		Sampler* GetSampler(ff::FFTranslator& tr, uint32_t stage);
		bool Prepare(D3DPRIMITIVETYPE pt, UINT stride);
		void Blit();
		rhi::Texture* ActiveBack() const { return m_scene ? m_sceneTex.get() : m_backTex.get(); }
		rhi::Texture* ActiveMsaa() const { return m_scene ? m_sceneMsaa.get() : m_msaaTex.get(); }
		bool SceneTargets(uint32_t w, uint32_t h);
		Pipeline* PostPipeline(uint8_t key, uint8_t samples);
		void DrawPost(Pipeline* pl, rhi::Texture* src, rhi::Texture* target, rhi::Texture* resolve, uint32_t strength);
		HRESULT DrawVertices(D3DPRIMITIVETYPE pt, UINT prims, const uint8_t* v, UINT stride);
		HRESULT DrawIndexed(D3DPRIMITIVETYPE pt, UINT prims, const uint8_t* idx, UINT indexSize,
			const uint8_t* v, UINT minIndex, UINT numVertices, UINT stride);

		Direct3D9* m_d3d;
		HWND m_hwnd = nullptr;
		DWORD m_behavior = 0;
		D3DPRESENT_PARAMETERS m_pp{};
		D3DCAPS9 m_caps{};
		SDL_Window* m_window = nullptr;
		std::unique_ptr<rhi::Device> m_dev;
		std::unique_ptr<Swapchain> m_swap;
		std::unique_ptr<Buffer> m_cbT, m_cbS, m_vring, m_iring;
		// m2mp: a frame that overflows a ring (wide views in the login scene:
		// terrain, trees and effects drawn from memory) grows it for the next
		// frames instead of dropping the rest of every frame, the UI included
		uint32_t m_ringFull = 0;	// 1 vertex, 2 index
		void GrowRings();
		std::unique_ptr<rhi::Texture> m_backTex, m_msaaTex, m_depthTex, m_offscreenDepthTex;
		// scene targets of the world at reduced resolution, CAS pass (BeginWorld/EndWorld)
		std::unique_ptr<rhi::Texture> m_sceneTex, m_sceneMsaa, m_sceneDepth, m_upTex;
		std::unordered_map<uint16_t, std::unique_ptr<Pipeline>> m_casPipes;   // key << 8 | samples
		ff::FFTranslator m_casTr;
		bool m_scene = false, m_casFailed = false, m_easuFailed = false;
		uint8_t m_passSamples = 1;
		std::vector<std::unique_ptr<rhi::Texture>> m_graveyard;
		std::unordered_map<uint64_t, std::unique_ptr<Pipeline>> m_pipelines;
		std::unordered_map<uint64_t, std::unique_ptr<Sampler>> m_samplers;
		ff::FFTranslator m_tr, m_blitTr;
		CommandList* m_cmd = nullptr;
		bool m_inPass = false;
		bool m_drawn = false;

		Surface9* m_back = nullptr;     // device references
		Surface9* m_autoDepth = nullptr;
		Surface9* m_rt = nullptr;
		Surface9* m_ds = nullptr;
		Texture9* m_tex[ff::kMaxStages]{};
		VertexBuffer9* m_vb = nullptr;
		UINT m_stride = 0;
		IndexBuffer9* m_ib = nullptr;
		DWORD m_fvf = 0;
		DWORD m_tss[2][32]{}, m_samp[2][16]{};   // trace only
		bool m_vs = false, m_ps = false;
		D3DVIEWPORT9 m_vp{};
		RECT m_scissor{};
		std::unordered_map<uint32_t, D3DMATRIX> m_transforms;

		DWORD m_clear = 0;
		Color m_clearColor{};
		float m_clearZ = 1.0f;
		uint8_t m_clearStencil = 0;

		uint32_t m_frame = 0;
		std::vector<uint32_t> m_shotFrames;   // M2MP_BRIDGE_SHOT=300,2000,...
		uint32_t m_traceFrame = 0;            // M2MP_BRIDGE_TRACE=<frame>: every draw of that frame to bridge_trace.txt
		FILE* m_trace = nullptr;
		std::vector<uint8_t> m_tmpV, m_tmpI;

		// m2mp: sun shadows
		struct ShadowCB { ff::Float4x4 mat0, mat1; ff::Float4 params, bias, light, fade, origin; };
		std::unique_ptr<rhi::Texture> m_shadowMap, m_shadowDepth;
		std::unique_ptr<Sampler> m_shadowSampler;
		std::unique_ptr<Buffer> m_cbShadow;
		uint32_t m_shadowSize = 0;
		int m_shadowCast = -1;          // cascade being drawn
		int m_shadowSupport = -1;       // -1 not checked yet
		bool m_shadowReceive = false, m_shadowReady = false;
	};

	// ======================================================================
	// Surface9
	Surface9::Surface9(Device9* dev, Kind kind, UINT w, UINT h, D3DFORMAT fmt, D3DPOOL pool, Texture9* parent, UINT level)
		: m_dev(dev), m_kind(kind), m_w(w), m_h(h), m_fmt(fmt), m_pool(pool), m_parent(parent), m_level(level)
	{
		if (!m_parent) m_dev->AddRef();
		Fmt f;
		if (m_kind == Kind::Plain && GetFmt(fmt, f) && !f.block) m_mem.resize(size_t(w) * h * f.bpp);
	}

	Surface9::~Surface9()
	{
		if (!m_parent) { m_dev->Bury(std::move(m_depth)); m_dev->Release(); }
	}

	// a texture level lives and dies with its texture (like D3D9 containers)
	ULONG STDMETHODCALLTYPE Surface9::AddRef() { return m_parent ? m_parent->AddRef() : ++m_ref; }
	ULONG STDMETHODCALLTYPE Surface9::Release()
	{
		if (m_parent) return m_parent->Release();
		const ULONG r = --m_ref;
		if (r == 0) delete this;
		return r;
	}

	HRESULT STDMETHODCALLTYPE Surface9::GetDevice(IDirect3DDevice9** out) { m_dev->AddRef(); *out = m_dev; return D3D_OK; }

	HRESULT STDMETHODCALLTYPE Surface9::GetContainer(REFIID, void** out)
	{
		if (!out) return D3DERR_INVALIDCALL;
		if (m_parent) { m_parent->AddRef(); *out = static_cast<IDirect3DTexture9*>(m_parent); return D3D_OK; }
		m_dev->AddRef(); *out = static_cast<IDirect3DDevice9*>(m_dev); return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Surface9::GetDesc(D3DSURFACE_DESC* d)
	{
		if (!d) return D3DERR_INVALIDCALL;
		if (m_parent) return m_parent->GetLevelDesc(m_level, d);
		DWORD usage = m_kind == Kind::Back ? D3DUSAGE_RENDERTARGET : (m_kind == Kind::Depth || m_kind == Kind::AutoDepth) ? D3DUSAGE_DEPTHSTENCIL : 0;
		*d = { m_fmt, D3DRTYPE_SURFACE, usage, m_pool, D3DMULTISAMPLE_NONE, 0, m_w, m_h };
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Surface9::LockRect(D3DLOCKED_RECT* lr, const RECT* r, DWORD flags)
	{
		if (m_parent) return m_parent->LockRect(m_level, lr, r, flags);
		if (m_kind != Kind::Plain || m_mem.empty() || !lr) return D3DERR_INVALIDCALL;
		Fmt f; GetFmt(m_fmt, f);
		lr->Pitch = INT(m_w * f.bpp);
		lr->pBits = m_mem.data() + (r ? size_t(r->top) * lr->Pitch + size_t(r->left) * f.bpp : 0);
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Surface9::UnlockRect() { return D3D_OK; }

	rhi::Texture* Surface9::ColorTarget()
	{
		if (m_kind == Kind::Back) return m_dev->BackTexture();
		if (m_parent) return m_parent->Gpu();
		return nullptr;
	}

	rhi::Texture* Surface9::DepthTarget()
	{
		if (m_kind == Kind::AutoDepth) return m_dev->AutoDepth();
		if (m_kind != Kind::Depth) return nullptr;
		if (!m_depth)
		{
			TextureDesc td; td.format = Format::D24_UNorm_S8_UInt; td.usage = TextureUsage::DepthStencil;
			td.width = m_w; td.height = m_h; td.debugName = "d3d9 depth";
			m_depth = m_dev->Rhi().CreateTexture(td);
		}
		return m_depth.get();
	}

	// ======================================================================
	// Texture9
	Texture9::Texture9(Device9* dev, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, const Fmt& info)
		: m_dev(dev), m_usage(usage), m_fmt(fmt), m_pool(pool), m_info(info)
	{
		m_dev->AddRef();
		UINT full = 1;
		for (UINT s = (std::max)(w, h); s > 1; s >>= 1) ++full;
		if (levels == 0 || levels > full) levels = full;
		if (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP)) levels = 1;
		m_levels.resize(levels);
		for (UINT l = 0; l < levels; ++l)
		{
			Level& lv = m_levels[l];
			lv.w = (std::max)(1u, w >> l); lv.h = (std::max)(1u, h >> l);
			lv.pitch = info.block ? (std::max)(1u, (lv.w + 3) / 4) * info.block : lv.w * info.bpp;
			lv.rows = info.block ? (std::max)(1u, (lv.h + 3) / 4) : lv.h;
		}
		m_surfaces.resize(levels, nullptr);
	}

	Texture9::~Texture9()
	{
		for (Surface9* s : m_surfaces) delete s;
		m_dev->Bury(std::move(m_gpu));
		m_dev->Release();
	}

	bool Texture9::Init()
	{
		TextureDesc td;
		td.format = m_info.gpu;
		td.width = m_levels[0].w; td.height = m_levels[0].h;
		td.mipLevels = uint32_t(m_levels.size());
		td.usage = (m_usage & D3DUSAGE_RENDERTARGET) ? TextureUsage::RenderTarget | TextureUsage::Sampled : TextureUsage::Sampled;
		td.debugName = "d3d9 texture";
		m_gpu = m_dev->Rhi().CreateTexture(td);
		return m_gpu != nullptr;
	}

	HRESULT STDMETHODCALLTYPE Texture9::GetDevice(IDirect3DDevice9** out) { m_dev->AddRef(); *out = m_dev; return D3D_OK; }

	HRESULT STDMETHODCALLTYPE Texture9::GetLevelDesc(UINT level, D3DSURFACE_DESC* d)
	{
		if (!d || level >= m_levels.size()) return D3DERR_INVALIDCALL;
		*d = { m_fmt, D3DRTYPE_SURFACE, m_usage, m_pool, D3DMULTISAMPLE_NONE, 0, m_levels[level].w, m_levels[level].h };
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Texture9::GetSurfaceLevel(UINT level, IDirect3DSurface9** out)
	{
		if (!out || level >= m_levels.size()) return D3DERR_INVALIDCALL;
		if (!m_surfaces[level])
			m_surfaces[level] = new Surface9(m_dev, Surface9::Kind::TexLevel, m_levels[level].w, m_levels[level].h, m_fmt, m_pool, this, level);
		AddRef();
		*out = m_surfaces[level];
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Texture9::LockRect(UINT level, D3DLOCKED_RECT* lr, const RECT* r, DWORD)
	{
		if (!lr || level >= m_levels.size() || (m_usage & D3DUSAGE_RENDERTARGET)) return D3DERR_INVALIDCALL;
		Level& lv = m_levels[level];
		if (lv.mem.empty()) lv.mem.resize(size_t(lv.pitch) * lv.rows);
		lv.dirty = true;
		size_t at = 0;
		if (r) at = m_info.block ? size_t(r->top / 4) * lv.pitch + size_t(r->left / 4) * m_info.block
			: size_t(r->top) * lv.pitch + size_t(r->left) * m_info.bpp;
		lr->Pitch = INT(lv.pitch);
		lr->pBits = lv.mem.data() + at;
		return D3D_OK;
	}

	rhi::Texture* Texture9::Resolve(CommandList& cmd)
	{
		if (!m_gpu) return nullptr;
		for (uint32_t l = 0; l < m_levels.size(); ++l)
		{
			Level& lv = m_levels[l];
			if (!lv.dirty || lv.mem.empty()) continue;
			lv.dirty = false;
			if (m_info.conv != C_NONE)
			{
				Convert(lv.mem.data(), lv.pitch, lv.w, lv.h, m_info.conv, m_conv);
				cmd.UpdateTexture(m_gpu.get(), l, 0, SubresourceData{ m_conv.data(), lv.w * 4, 0 });
			}
			else
				cmd.UpdateTexture(m_gpu.get(), l, 0, SubresourceData{ lv.mem.data(), lv.pitch, 0 });
		}
		return m_gpu.get();
	}

	// ======================================================================
	// Direct3D9: one adapter, the modes of the primary display
	HRESULT STDMETHODCALLTYPE Direct3D9::GetAdapterIdentifier(UINT adapter, DWORD, D3DADAPTER_IDENTIFIER9* id)
	{
		if (adapter != 0 || !id) return D3DERR_INVALIDCALL;
		std::memset(id, 0, sizeof(*id));
		std::snprintf(id->Driver, sizeof(id->Driver), "m2mp-sdlgpu");
		std::snprintf(id->Description, sizeof(id->Description), "SDL3 GPU (%s)", SDL_GetPlatform());
		std::snprintf(id->DeviceName, sizeof(id->DeviceName), "DISPLAY1");
		return D3D_OK;
	}

	const std::vector<Direct3D9::Mode>& Direct3D9::Modes()
	{
		if (!m_modes.empty()) return m_modes;
		const SDL_DisplayID disp = SDL_GetPrimaryDisplay();
		int n = 0;
		if (SDL_DisplayMode** list = SDL_GetFullscreenDisplayModes(disp, &n))
		{
			for (int i = 0; i < n; ++i)
			{
				const Mode m{ UINT(list[i]->w), UINT(list[i]->h), UINT(list[i]->refresh_rate + 0.5f) };
				if (std::none_of(m_modes.begin(), m_modes.end(), [&](const Mode& o) { return o.w == m.w && o.h == m.h && o.hz == m.hz; }))
					m_modes.push_back(m);
			}
			SDL_free(list);
		}
#ifdef __APPLE__
		SDL_Rect bounds{};
		if (SDL_GetDisplayBounds(disp, &bounds) && bounds.w > 0 && bounds.h > 0)
		{
			const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(disp);
			const Mode m{ UINT(bounds.w), UINT(bounds.h), desktop ? UINT(desktop->refresh_rate + 0.5f) : 60u };
			if (std::none_of(m_modes.begin(), m_modes.end(), [&](const Mode& o) { return o.w == m.w && o.h == m.h; }))
				m_modes.push_back(m);
		}
#endif
		if (m_modes.empty())
		{
			const SDL_DisplayMode* d = SDL_GetDesktopDisplayMode(disp);
			m_modes.push_back(d ? Mode{ UINT(d->w), UINT(d->h), UINT(d->refresh_rate + 0.5f) } : Mode{ 1920, 1080, 60 });
		}
		return m_modes;
	}

	UINT STDMETHODCALLTYPE Direct3D9::GetAdapterModeCount(UINT adapter, D3DFORMAT fmt)
	{
		return adapter == 0 && (fmt == D3DFMT_X8R8G8B8 || fmt == D3DFMT_A8R8G8B8) ? UINT(Modes().size()) : 0;
	}

	HRESULT STDMETHODCALLTYPE Direct3D9::EnumAdapterModes(UINT adapter, D3DFORMAT fmt, UINT mode, D3DDISPLAYMODE* out)
	{
		if (!out || mode >= GetAdapterModeCount(adapter, fmt)) return D3DERR_INVALIDCALL;
		const Mode& m = Modes()[mode];
		*out = { m.w, m.h, m.hz, D3DFMT_X8R8G8B8 };
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Direct3D9::GetAdapterDisplayMode(UINT adapter, D3DDISPLAYMODE* out)
	{
		if (adapter != 0 || !out) return D3DERR_INVALIDCALL;
		const SDL_DisplayMode* d = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
		*out = { d ? UINT(d->w) : 1920u, d ? UINT(d->h) : 1080u, d ? UINT(d->refresh_rate + 0.5f) : 60u, D3DFMT_X8R8G8B8 };
		return D3D_OK;
	}

	UINT STDMETHODCALLTYPE Direct3D9::GetAdapterModeCountEx(UINT adapter, const D3DDISPLAYMODEFILTER* filter)
	{
		return GetAdapterModeCount(adapter, filter ? filter->Format : D3DFMT_X8R8G8B8);
	}

	HRESULT STDMETHODCALLTYPE Direct3D9::EnumAdapterModesEx(UINT adapter, const D3DDISPLAYMODEFILTER* filter, UINT mode, D3DDISPLAYMODEEX* out)
	{
		D3DDISPLAYMODE m;
		const HRESULT hr = EnumAdapterModes(adapter, filter ? filter->Format : D3DFMT_X8R8G8B8, mode, &m);
		if (FAILED(hr) || !out) return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
		out->Width = m.Width; out->Height = m.Height; out->RefreshRate = m.RefreshRate; out->Format = m.Format;
		out->ScanLineOrdering = D3DSCANLINEORDERING_PROGRESSIVE;
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Direct3D9::GetAdapterDisplayModeEx(UINT adapter, D3DDISPLAYMODEEX* out, D3DDISPLAYROTATION* rot)
	{
		D3DDISPLAYMODE m;
		const HRESULT hr = GetAdapterDisplayMode(adapter, &m);
		if (FAILED(hr) || !out) return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
		out->Width = m.Width; out->Height = m.Height; out->RefreshRate = m.RefreshRate; out->Format = m.Format;
		out->ScanLineOrdering = D3DSCANLINEORDERING_PROGRESSIVE;
		if (rot) *rot = D3DDISPLAYROTATION_IDENTITY;
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Direct3D9::CheckDeviceFormat(UINT adapter, D3DDEVTYPE type, D3DFORMAT, DWORD usage, D3DRESOURCETYPE, D3DFORMAT fmt)
	{
		if (adapter != 0 || type != D3DDEVTYPE_HAL) return D3DERR_NOTAVAILABLE;
		if (usage & D3DUSAGE_DEPTHSTENCIL) return IsDepthFormat(fmt) ? D3D_OK : D3DERR_NOTAVAILABLE;
		Fmt f;
		if (!GetFmt(fmt, f)) return D3DERR_NOTAVAILABLE;
		if ((usage & D3DUSAGE_RENDERTARGET) && fmt != D3DFMT_A8R8G8B8 && fmt != D3DFMT_X8R8G8B8) return D3DERR_NOTAVAILABLE;
		return D3D_OK;
	}

	void Direct3D9::FillCaps(D3DCAPS9& c, const DeviceCaps* rc)
	{
		std::memset(&c, 0, sizeof(c));
		c.DeviceType = D3DDEVTYPE_HAL;
		c.Caps2 = D3DCAPS2_DYNAMICTEXTURES | D3DCAPS2_FULLSCREENGAMMA;
		c.PresentationIntervals = D3DPRESENT_INTERVAL_IMMEDIATE | D3DPRESENT_INTERVAL_ONE;
		c.DevCaps = D3DDEVCAPS_HWTRANSFORMANDLIGHT | D3DDEVCAPS_HWRASTERIZATION | D3DDEVCAPS_DRAWPRIMTLVERTEX
			| D3DDEVCAPS_TEXTUREVIDEOMEMORY | D3DDEVCAPS_TLVERTEXSYSTEMMEMORY | D3DDEVCAPS_TLVERTEXVIDEOMEMORY
			| D3DDEVCAPS_EXECUTESYSTEMMEMORY | D3DDEVCAPS_EXECUTEVIDEOMEMORY | D3DDEVCAPS_CANRENDERAFTERFLIP
			| D3DDEVCAPS_DRAWPRIMITIVES2 | D3DDEVCAPS_DRAWPRIMITIVES2EX;
		c.PrimitiveMiscCaps = D3DPMISCCAPS_CULLNONE | D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW | D3DPMISCCAPS_COLORWRITEENABLE
			| D3DPMISCCAPS_CLIPTLVERTS | D3DPMISCCAPS_BLENDOP | D3DPMISCCAPS_MASKZ | D3DPMISCCAPS_SEPARATEALPHABLEND;
		c.RasterCaps = D3DPRASTERCAPS_DITHER | D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_FOGVERTEX | D3DPRASTERCAPS_FOGTABLE
			| D3DPRASTERCAPS_MIPMAPLODBIAS | D3DPRASTERCAPS_ANISOTROPY | D3DPRASTERCAPS_WFOG | D3DPRASTERCAPS_ZFOG
			| D3DPRASTERCAPS_SCISSORTEST | D3DPRASTERCAPS_DEPTHBIAS | D3DPRASTERCAPS_SLOPESCALEDEPTHBIAS;
		c.ZCmpCaps = c.AlphaCmpCaps = 0xFF;
		c.SrcBlendCaps = c.DestBlendCaps = 0x1FFF;
		c.ShadeCaps = D3DPSHADECAPS_COLORGOURAUDRGB | D3DPSHADECAPS_SPECULARGOURAUDRGB | D3DPSHADECAPS_ALPHAGOURAUDBLEND | D3DPSHADECAPS_FOGGOURAUD;
		c.TextureCaps = D3DPTEXTURECAPS_ALPHA | D3DPTEXTURECAPS_MIPMAP | D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_PROJECTED;
		c.TextureFilterCaps = c.CubeTextureFilterCaps = D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MINFANISOTROPIC
			| D3DPTFILTERCAPS_MIPFPOINT | D3DPTFILTERCAPS_MIPFLINEAR | D3DPTFILTERCAPS_MAGFPOINT | D3DPTFILTERCAPS_MAGFLINEAR | D3DPTFILTERCAPS_MAGFANISOTROPIC;
		c.TextureAddressCaps = D3DPTADDRESSCAPS_WRAP | D3DPTADDRESSCAPS_MIRROR | D3DPTADDRESSCAPS_CLAMP | D3DPTADDRESSCAPS_INDEPENDENTUV
			| ((!rc || rc->samplerBorder) ? D3DPTADDRESSCAPS_BORDER : 0);
		c.LineCaps = D3DLINECAPS_TEXTURE | D3DLINECAPS_ZTEST | D3DLINECAPS_BLEND | D3DLINECAPS_ALPHACMP | D3DLINECAPS_FOG;
		c.MaxTextureWidth = c.MaxTextureHeight = rc ? rc->maxTextureSize : 8192;
		c.MaxTextureRepeat = 8192; c.MaxTextureAspectRatio = 8192; c.MaxAnisotropy = 16;
		c.MaxVertexW = 1e10f; c.GuardBandLeft = c.GuardBandTop = -1e8f; c.GuardBandRight = c.GuardBandBottom = 1e8f;
		c.StencilCaps = 0x1FF;
		c.FVFCaps = 8;
		c.TextureOpCaps = D3DTEXOPCAPS_DISABLE | D3DTEXOPCAPS_SELECTARG1 | D3DTEXOPCAPS_SELECTARG2 | D3DTEXOPCAPS_MODULATE
			| D3DTEXOPCAPS_MODULATE2X | D3DTEXOPCAPS_MODULATE4X | D3DTEXOPCAPS_ADD | D3DTEXOPCAPS_ADDSIGNED | D3DTEXOPCAPS_SUBTRACT
			| D3DTEXOPCAPS_BLENDDIFFUSEALPHA | D3DTEXOPCAPS_BLENDTEXTUREALPHA | D3DTEXOPCAPS_BLENDCURRENTALPHA;
		c.MaxTextureBlendStages = c.MaxSimultaneousTextures = ff::kMaxStages;
		c.VertexProcessingCaps = D3DVTXPCAPS_TEXGEN | D3DVTXPCAPS_MATERIALSOURCE7 | D3DVTXPCAPS_DIRECTIONALLIGHTS
			| D3DVTXPCAPS_POSITIONALLIGHTS | D3DVTXPCAPS_LOCALVIEWER;
		c.MaxActiveLights = ff::kMaxLights;
		c.MaxPointSize = 1.0f;
		c.MaxPrimitiveCount = 0xFFFFF; c.MaxVertexIndex = 0xFFFFFF;
		c.MaxStreams = 1; c.MaxStreamStride = 255;
		c.NumSimultaneousRTs = 1;
		c.StretchRectFilterCaps = D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MAGFPOINT;
		// no shader models: the client keeps its fixed-function paths
		c.VertexShaderVersion = D3DVS_VERSION(0, 0);
		c.PixelShaderVersion = D3DPS_VERSION(0, 0);
	}

	HRESULT STDMETHODCALLTYPE Direct3D9::GetDeviceCaps(UINT adapter, D3DDEVTYPE type, D3DCAPS9* caps)
	{
		if (!caps) return D3DERR_INVALIDCALL;
		if (adapter != 0 || type != D3DDEVTYPE_HAL) { std::memset(caps, 0, sizeof(*caps)); return D3DERR_NOTAVAILABLE; }
		FillCaps(*caps, nullptr);
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Direct3D9::CreateDevice(UINT adapter, D3DDEVTYPE type, HWND focus, DWORD behavior, D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out)
	{
		IDirect3DDevice9Ex* ex = nullptr;
		const HRESULT hr = CreateDeviceEx(adapter, type, focus, behavior, pp, nullptr, &ex);
		if (out) *out = ex;
		return hr;
	}

	HRESULT STDMETHODCALLTYPE Direct3D9::CreateDeviceEx(UINT adapter, D3DDEVTYPE type, HWND focus, DWORD behavior, D3DPRESENT_PARAMETERS* pp,
		D3DDISPLAYMODEEX*, IDirect3DDevice9Ex** out)
	{
		if (!out || !pp || adapter != 0 || type != D3DDEVTYPE_HAL) return D3DERR_INVALIDCALL;
		*out = nullptr;
		Device9* d = new Device9(this);
		if (!d->Init(pp->hDeviceWindow ? pp->hDeviceWindow : focus, behavior, *pp))
		{
			d->Release();
			return D3DERR_NOTAVAILABLE;
		}
		*out = d;
		return D3D_OK;
	}

	// ======================================================================
	// Device9
	namespace
	{
		SDL_Window* FindSdlWindow(HWND hwnd)
		{
#ifdef _WIN32
			int n = 0;
			SDL_Window* found = nullptr;
			if (SDL_Window** list = SDL_GetWindows(&n))
			{
				for (int i = 0; i < n && !found; ++i)
					if (SDL_GetPointerProperty(SDL_GetWindowProperties(list[i]), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr) == hwnd)
						found = list[i];
				SDL_free(list);
			}
			return found;
#else
			return reinterpret_cast<SDL_Window*>(hwnd);   // the platform layer hands out the SDL_Window
#endif
		}

		Api ApiFromEnv()
		{
			const char* a = std::getenv("M2MP_GPU_API");
			if (a && !std::strcmp(a, "vulkan")) return Api::Vulkan;
			if (a && !std::strcmp(a, "d3d12")) return Api::D3D12;
			if (a && !std::strcmp(a, "metal")) return Api::Metal;
#if defined(_WIN32)
			return Api::D3D12;
#elif defined(__APPLE__)
			return Api::Metal;
#else
			return Api::Vulkan;
#endif
		}
	}

	HRESULT STDMETHODCALLTYPE Direct3D9::CheckDeviceMultiSampleType(UINT adapter, D3DDEVTYPE type, D3DFORMAT format, BOOL,
		D3DMULTISAMPLE_TYPE ms, DWORD* quality)
	{
		if (quality) *quality = 0;
		if (adapter != 0 || type != D3DDEVTYPE_HAL) return D3DERR_NOTAVAILABLE;
		Fmt fmt;
		const bool depth = IsDepthFormat(format);
		if (!depth && (!GetFmt(format, fmt) || fmt.block)) return D3DERR_NOTAVAILABLE;
		if (ms == D3DMULTISAMPLE_NONE) { if (quality) *quality = 1; return D3D_OK; }
		if (ms != D3DMULTISAMPLE_2_SAMPLES && ms != D3DMULTISAMPLE_4_SAMPLES && ms != D3DMULTISAMPLE_8_SAMPLES)
			return D3DERR_NOTAVAILABLE;
		if (m_msaaColorMask < 0)
		{
			m_msaaColorMask = 0;
			const Api api = ApiFromEnv();
			const char* driver = api == Api::Metal ? "metal" : api == Api::Vulkan ? "vulkan" : "direct3d12";
			SDL_GPUDevice* gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL,
				std::getenv("M2MP_GPU_DEBUG") != nullptr, driver);
			if (gpu)
			{
				const SDL_GPUTextureFormat color = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
				const SDL_GPUTextureFormat d24 = SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
				const SDL_GPUTextureFormat depthFormat = SDL_GPUTextureSupportsFormat(gpu, d24, SDL_GPU_TEXTURETYPE_2D,
					SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET) ? d24 : SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
				for (int i = 1; i <= 3; ++i)
				{
					const auto count = SDL_GPUSampleCount(i);
					if (SDL_GPUTextureSupportsFormat(gpu, color, SDL_GPU_TEXTURETYPE_2D,
						SDL_GPU_TEXTUREUSAGE_COLOR_TARGET) && SDL_GPUTextureSupportsSampleCount(gpu, color, count))
						m_msaaColorMask |= 1 << i;
					if (SDL_GPUTextureSupportsFormat(gpu, depthFormat, SDL_GPU_TEXTURETYPE_2D,
						SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET) && SDL_GPUTextureSupportsSampleCount(gpu, depthFormat, count))
						m_msaaDepthMask |= 1 << i;
				}
				SDL_DestroyGPUDevice(gpu);
			}
		}
		const int bit = ms == D3DMULTISAMPLE_2_SAMPLES ? 1 : ms == D3DMULTISAMPLE_4_SAMPLES ? 2 : 3;
		if (!((depth ? m_msaaDepthMask : m_msaaColorMask) & (1 << bit))) return D3DERR_NOTAVAILABLE;
		if (quality) *quality = 1;
		return D3D_OK;
	}

	bool Device9::Init(HWND window, DWORD behavior, const D3DPRESENT_PARAMETERS& pp)
	{
		m_hwnd = window;
		m_behavior = behavior;
		m_pp = pp;
		m_window = FindSdlWindow(window);
		if (!m_window) { Log("d3d9bridge: no SDL window for the device window"); return false; }
		WindowSize(m_pp);

		DeviceDesc dd;
		dd.backend = Backend::SDL3GPU;
		dd.api = ApiFromEnv();
		const char* pack = std::getenv("M2MP_SHADER_PACK");
		dd.shaderPack = pack && *pack ? pack : "shaders";
		dd.debug = std::getenv("M2MP_GPU_DEBUG") != nullptr;
		std::string err;
		m_dev = CreateDevice(dd, &err);
		if (!m_dev) { Log("d3d9bridge: GPU device: %s", err.c_str()); return false; }
		if (std::getenv("M2MP_GPU_TIMING")) { m_dev->SetGpuTiming(true); Log("d3d9bridge: GPU timing on (frames wait for the GPU)"); }

		SwapchainDesc sd;
		sd.nativeWindow = m_window;
		sd.width = m_pp.BackBufferWidth; sd.height = m_pp.BackBufferHeight;
		sd.vsync = m_pp.PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE;
		m_swap = m_dev->CreateSwapchain(sd);
		if (!m_swap) { Log("d3d9bridge: swapchain: %s", m_dev->LastError().c_str()); return false; }

		BufferDesc ub; ub.usage = BufferUsage::Uniform; ub.memory = MemoryUsage::Dynamic;
		ub.size = sizeof(ff::FFTransformsCB); m_cbT = m_dev->CreateBuffer(ub);
		ub.size = sizeof(ff::FFStateCB); m_cbS = m_dev->CreateBuffer(ub);
		BufferDesc rb; rb.memory = MemoryUsage::Dynamic;
		rb.usage = BufferUsage::Vertex; rb.size = 32u << 20; rb.debugName = "d3d9 vertex ring"; m_vring = m_dev->CreateBuffer(rb);
		rb.usage = BufferUsage::Index; rb.size = 8u << 20; rb.debugName = "d3d9 index ring"; m_iring = m_dev->CreateBuffer(rb);
		if (!m_cbT || !m_cbS || !m_vring || !m_iring || !CreateTargets()) { Log("d3d9bridge: resources: %s", m_dev->LastError().c_str()); return false; }

		Direct3D9::FillCaps(m_caps, &m_dev->Caps());

		const D3DFORMAT backFmt = m_pp.BackBufferFormat == D3DFMT_UNKNOWN ? D3DFMT_X8R8G8B8 : m_pp.BackBufferFormat;
		m_back = new Surface9(this, Surface9::Kind::Back, m_pp.BackBufferWidth, m_pp.BackBufferHeight, backFmt, D3DPOOL_DEFAULT);
		Set(m_rt, m_back);
		if (m_pp.EnableAutoDepthStencil)
		{
			m_autoDepth = new Surface9(this, Surface9::Kind::AutoDepth, m_pp.BackBufferWidth, m_pp.BackBufferHeight, m_pp.AutoDepthStencilFormat, D3DPOOL_DEFAULT);
			Set(m_ds, m_autoDepth);
		}
		FullViewport(m_pp.BackBufferWidth, m_pp.BackBufferHeight);

		// Present: back buffer texture -> swapchain, one textured RHW quad
		m_blitTr.SetRenderState(dx9::RS_ZENABLE, 0);
		m_blitTr.SetRenderState(dx9::RS_ZWRITEENABLE, 0);
		m_blitTr.SetRenderState(dx9::RS_CULLMODE, dx9::CULL_NONE);
		m_blitTr.SetRenderState(dx9::RS_LIGHTING, 0);
		m_blitTr.SetRenderState(dx9::RS_ALPHABLENDENABLE, 0);
		m_blitTr.SetRenderState(dx9::RS_FOGENABLE, 0);
		m_blitTr.SetTextureStageState(0, dx9::TSS_COLOROP, dx9::TOP_SELECTARG1);
		m_blitTr.SetTextureStageState(0, dx9::TSS_COLORARG1, dx9::TA_TEXTURE);
		m_blitTr.SetTextureStageState(0, dx9::TSS_ALPHAOP, dx9::TOP_SELECTARG1);
		m_blitTr.SetTextureStageState(0, dx9::TSS_ALPHAARG1, dx9::TA_TEXTURE);
		m_blitTr.SetTextureStageState(1, dx9::TSS_COLOROP, dx9::TOP_DISABLE);
		m_blitTr.SetTextureStageState(1, dx9::TSS_ALPHAOP, dx9::TOP_DISABLE);
		m_blitTr.SetSamplerState(0, dx9::SAMP_MINFILTER, dx9::TEXF_LINEAR);
		m_blitTr.SetSamplerState(0, dx9::SAMP_MAGFILTER, dx9::TEXF_LINEAR);
		m_blitTr.SetSamplerState(0, dx9::SAMP_MIPFILTER, dx9::TEXF_NONE);
		m_blitTr.SetSamplerState(0, dx9::SAMP_ADDRESSU, dx9::TADDRESS_CLAMP);
		m_blitTr.SetSamplerState(0, dx9::SAMP_ADDRESSV, dx9::TADDRESS_CLAMP);
		m_blitTr.SetFVF(dx9::FVF_XYZRHW | (1 << dx9::FVF_TEXCOUNT_SHIFT));
		m_blitTr.SetTargetFormats(m_swap->BackBufferFormat(), Format::Unknown, false);

		if (const char* t = std::getenv("M2MP_BRIDGE_TRACE")) m_traceFrame = uint32_t(std::strtoul(t, nullptr, 10));
		if (const char* s = std::getenv("M2MP_BRIDGE_SHOT"))
			for (char* e = nullptr; *s; s = *e ? e + 1 : e) { m_shotFrames.push_back(uint32_t(std::strtoul(s, &e, 10))); if (e == s) break; }
		g_liveDevice = this;
		Log("d3d9bridge: %s on %s, back buffer %ux%u, shader pack %s", m_dev->Caps().apiName.c_str(),
			m_dev->Caps().adapterName.c_str(), m_pp.BackBufferWidth, m_pp.BackBufferHeight, dd.shaderPack);
		return true;
	}

	Device9::~Device9()
	{
		if (g_liveDevice == this) g_liveDevice = nullptr;
		if (m_cmd) { EndPass(); m_dev->EndFrame(); m_cmd = nullptr; }
		for (auto*& t : m_tex) Set(t, static_cast<Texture9*>(nullptr));
		Set(m_vb, static_cast<VertexBuffer9*>(nullptr));
		Set(m_ib, static_cast<IndexBuffer9*>(nullptr));
		m_graveyard.clear();
		m_d3d->Release();
	}

	// D3D9: a windowed back buffer of 0 x 0 takes the size of the window's client area
	void Device9::WindowSize(D3DPRESENT_PARAMETERS& pp)
	{
		if (pp.BackBufferWidth && pp.BackBufferHeight) return;
		int w = 0, h = 0;
#ifdef __APPLE__
		SDL_GetWindowSize(m_window, &w, &h);
#else
		SDL_GetWindowSizeInPixels(m_window, &w, &h);
#endif
		if (!pp.BackBufferWidth) pp.BackBufferWidth = UINT((std::max)(1, w));
		if (!pp.BackBufferHeight) pp.BackBufferHeight = UINT((std::max)(1, h));
	}

	void Device9::PixelSize(UINT& w, UINT& h) const
	{
		w = m_pp.BackBufferWidth; h = m_pp.BackBufferHeight;
#ifdef __APPLE__
		int logicalW = 0, logicalH = 0, pixelW = 0, pixelH = 0;
		SDL_GetWindowSize(m_window, &logicalW, &logicalH);
		SDL_GetWindowSizeInPixels(m_window, &pixelW, &pixelH);
		if (logicalW > 0 && logicalH > 0 && pixelW > 0 && pixelH > 0)
		{
			w = UINT((uint64_t(w) * pixelW + logicalW / 2) / logicalW);
			h = UINT((uint64_t(h) * pixelH + logicalH / 2) / logicalH);
		}
#endif
	}

	bool Device9::CreateTargets()
	{
		UINT w, h;
		PixelSize(w, h);
		TextureDesc td; td.format = Format::BGRA8_UNorm; td.usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
		td.width = (std::max)(1u, w); td.height = (std::max)(1u, h); td.debugName = "d3d9 back buffer";
		auto back = m_dev->CreateTexture(td);
		if (!back) return false;
		uint8_t samples = uint8_t(m_pp.MultiSampleType);
		if (samples != 2 && samples != 4 && samples != 8) samples = 1;
		std::unique_ptr<rhi::Texture> color, depth, offscreenDepth;
		for (;;)
		{
			color.reset(); depth.reset(); offscreenDepth.reset();
			if (samples == 1 || (m_dev->SupportsSampleCount(Format::BGRA8_UNorm, samples) &&
				(!m_pp.EnableAutoDepthStencil || m_dev->SupportsSampleCount(Format::D24_UNorm_S8_UInt, samples))))
			{
				if (samples > 1)
				{
					td.usage = TextureUsage::RenderTarget; td.sampleCount = samples; td.debugName = "d3d9 msaa color";
					color = m_dev->CreateTexture(td);
				}
				if (samples == 1 || color)
				{
					if (m_pp.EnableAutoDepthStencil)
					{
						td.format = Format::D24_UNorm_S8_UInt; td.usage = TextureUsage::DepthStencil; td.sampleCount = samples;
						td.debugName = "d3d9 auto depth";
						depth = m_dev->CreateTexture(td);
						if (depth && samples > 1)
						{
							td.sampleCount = 1; td.debugName = "d3d9 offscreen depth";
							offscreenDepth = m_dev->CreateTexture(td);
						}
					}
					if (!m_pp.EnableAutoDepthStencil || (depth && (samples == 1 || offscreenDepth))) break;
				}
			}
			if (samples == 1) return false;
			samples /= 2;
		}
		m_pp.MultiSampleType = samples == 1 ? D3DMULTISAMPLE_NONE : D3DMULTISAMPLE_TYPE(samples);
		m_pp.MultiSampleQuality = 0;
		Bury(std::move(m_backTex)); Bury(std::move(m_msaaTex)); Bury(std::move(m_depthTex)); Bury(std::move(m_offscreenDepthTex));
		m_backTex = std::move(back); m_msaaTex = std::move(color); m_depthTex = std::move(depth);
		m_offscreenDepthTex = std::move(offscreenDepth);
		return true;
	}

	rhi::Viewport Device9::GpuViewport() const
	{
		rhi::Viewport vp = m_tr.GetViewport();
		if (m_rt == m_back && ActiveBack())
		{
			const float sx = float(ActiveBack()->Desc().width) / float(m_pp.BackBufferWidth);
			const float sy = float(ActiveBack()->Desc().height) / float(m_pp.BackBufferHeight);
			vp.x *= sx; vp.y *= sy; vp.width *= sx; vp.height *= sy;
		}
		return vp;
	}

	rhi::Rect Device9::GpuScissor() const
	{
		rhi::Rect r{ int32_t(m_scissor.left), int32_t(m_scissor.top), int32_t(m_scissor.right), int32_t(m_scissor.bottom) };
		if (m_rt == m_back && ActiveBack())
		{
			const float sx = float(ActiveBack()->Desc().width) / float(m_pp.BackBufferWidth);
			const float sy = float(ActiveBack()->Desc().height) / float(m_pp.BackBufferHeight);
			r.left = int32_t(std::lround(r.left * sx)); r.right = int32_t(std::lround(r.right * sx));
			r.top = int32_t(std::lround(r.top * sy)); r.bottom = int32_t(std::lround(r.bottom * sy));
		}
		return r;
	}

	void Device9::FullViewport(UINT w, UINT h)
	{
		m_vp = { 0, 0, w, h, 0.0f, 1.0f };
		// Keep RHW/UI coordinates logical; only the GPU viewport uses pixels.
		m_tr.SetViewport(0, 0, float(w), float(h), 0, 1);
		m_scissor = { 0, 0, LONG(w), LONG(h) };
		if (m_inPass) { m_cmd->SetViewport(GpuViewport()); m_cmd->SetScissor(GpuScissor()); }
	}

	UINT STDMETHODCALLTYPE Device9::GetAvailableTextureMem()
	{
		const uint64_t m = m_dev->Caps().dedicatedVideoMemory;
		return UINT((std::min<uint64_t>)(m ? m : (1ull << 30), 0x7FFFFFFFull));
	}

	HRESULT STDMETHODCALLTYPE Device9::ResetEx(D3DPRESENT_PARAMETERS* pp, D3DDISPLAYMODEEX*)
	{
		if (!pp) return D3DERR_INVALIDCALL;
		WindowSize(*pp);
		EndPass();
		if (m_cmd) { m_dev->EndFrame(); m_cmd = nullptr; }
		m_pp.BackBufferWidth = pp->BackBufferWidth; m_pp.BackBufferHeight = pp->BackBufferHeight;
		m_pp.PresentationInterval = pp->PresentationInterval;
		m_pp.MultiSampleType = pp->MultiSampleType; m_pp.MultiSampleQuality = pp->MultiSampleQuality;
		if (!CreateTargets()) return D3DERR_DEVICELOST;
		m_swap->SetVsync(pp->PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE);
		const D3DFORMAT backFmt = pp->BackBufferFormat == D3DFMT_UNKNOWN ? D3DFMT_X8R8G8B8 : pp->BackBufferFormat;
		Surface9* back = new Surface9(this, Surface9::Kind::Back, pp->BackBufferWidth, pp->BackBufferHeight, backFmt, D3DPOOL_DEFAULT);
		Set(m_rt, back);
		if (m_back) m_back->Release();
		m_back = back;
		if (m_autoDepth)
		{
			Surface9* depth = new Surface9(this, Surface9::Kind::AutoDepth, pp->BackBufferWidth, pp->BackBufferHeight, m_pp.AutoDepthStencilFormat, D3DPOOL_DEFAULT);
			Set(m_ds, depth);
			m_autoDepth->Release();
			m_autoDepth = depth;
		}
		FullViewport(pp->BackBufferWidth, pp->BackBufferHeight);
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::CreateTexture(UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, IDirect3DTexture9** out, HANDLE*)
	{
		if (!out || !w || !h) return D3DERR_INVALIDCALL;
		*out = nullptr;
		Fmt f;
		if (!GetFmt(fmt, f) || (usage & D3DUSAGE_DEPTHSTENCIL)) { Once(M_FORMAT, "texture format or depth texture"); return D3DERR_NOTAVAILABLE; }
		if ((usage & D3DUSAGE_RENDERTARGET) && f.block) return D3DERR_NOTAVAILABLE;
		Texture9* t = new Texture9(this, w, h, levels, usage, fmt, pool, f);
		if (!t->Init()) { Log("d3d9bridge: texture %ux%u: %s", w, h, m_dev->LastError().c_str()); t->Release(); return D3DERR_OUTOFVIDEOMEMORY; }
		*out = t;
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::CreateOffscreenPlainSurface(UINT w, UINT h, D3DFORMAT fmt, D3DPOOL pool, IDirect3DSurface9** out, HANDLE*)
	{
		Fmt f;
		if (!out || !GetFmt(fmt, f) || f.block) return D3DERR_INVALIDCALL;
		*out = new Surface9(this, Surface9::Kind::Plain, w, h, fmt, pool);
		return D3D_OK;
	}

	// Back buffer or a small offscreen render target -> CPU surface.
	HRESULT STDMETHODCALLTYPE Device9::GetRenderTargetData(IDirect3DSurface9* rt, IDirect3DSurface9* dst)
	{
		auto* src = static_cast<Surface9*>(rt);
		auto* d = static_cast<Surface9*>(dst);
		if (!src || !d || (src->GetKind() != Surface9::Kind::Back && src->GetKind() != Surface9::Kind::TexLevel) ||
			d->GetKind() != Surface9::Kind::Plain || !src->ColorTarget()) return D3DERR_INVALIDCALL;
		// the GPU texture's size: on Retina the back buffer is larger than its logical size
		if (src->ColorTarget()->Desc().width != d->Width() || src->ColorTarget()->Desc().height != d->Height()) return D3DERR_INVALIDCALL;
		D3DSURFACE_DESC sd, dd;
		if (FAILED(src->GetDesc(&sd)) || FAILED(d->GetDesc(&dd)) ||
			(sd.Format != D3DFMT_X8R8G8B8 && sd.Format != D3DFMT_A8R8G8B8) ||
			dd.Format != sd.Format || dd.Pool != D3DPOOL_SYSTEMMEM || !src->ColorTarget()) return D3DERR_INVALIDCALL;
		if (m_cmd) { EndPass(); m_dev->EndFrame(); m_cmd = nullptr; }   // what was drawn so far
		std::vector<uint8_t> rgba;
		if (!m_dev->ReadTexture(src->ColorTarget(), rgba)) return D3DERR_INVALIDCALL;
		if (rgba.size() < size_t(d->Width()) * d->Height() * 4)
			return D3DERR_INVALIDCALL;
		D3DLOCKED_RECT lr;
		if (FAILED(d->LockRect(&lr, nullptr, 0)))
			return D3DERR_INVALIDCALL;
		for (UINT y = 0; y < d->Height(); ++y)
		{
			uint8_t* row = static_cast<uint8_t*>(lr.pBits) + size_t(y) * lr.Pitch;
			const uint8_t* s = rgba.data() + size_t(y) * d->Width() * 4;
			for (UINT x = 0; x < d->Width(); ++x) { row[x * 4] = s[x * 4 + 2]; row[x * 4 + 1] = s[x * 4 + 1]; row[x * 4 + 2] = s[x * 4]; row[x * 4 + 3] = 255; }
		}
		d->UnlockRect();
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::SetRenderTarget(DWORD index, IDirect3DSurface9* s)
	{
		if (index != 0) { Once(M_MRT, "render target index > 0"); return D3DERR_INVALIDCALL; }
		auto* surf = static_cast<Surface9*>(s);
		if (!surf || !surf->ColorTarget()) return D3DERR_INVALIDCALL;
		if (surf != m_rt) { FlushClear(); Set(m_rt, surf); }
		FullViewport(surf->Width(), surf->Height());
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::GetRenderTarget(DWORD index, IDirect3DSurface9** out)
	{
		if (!out || index != 0 || !m_rt) return D3DERR_INVALIDCALL;
		m_rt->AddRef(); *out = m_rt;
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::SetDepthStencilSurface(IDirect3DSurface9* s)
	{
		auto* surf = static_cast<Surface9*>(s);
		if (surf != m_ds) { FlushClear(); Set(m_ds, surf); }
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::GetDepthStencilSurface(IDirect3DSurface9** out)
	{
		if (!out) return D3DERR_INVALIDCALL;
		*out = m_ds;
		if (!m_ds) return D3DERR_NOTFOUND;
		m_ds->AddRef();
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::Clear(DWORD count, const D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil)
	{
		if (m_trace) std::fprintf(m_trace, "clear flags=%lx count=%lu rt=%ux%u vp=%lux%lu\n", flags, count, m_rt ? m_rt->Width() : 0, m_rt ? m_rt->Height() : 0, m_vp.Width, m_vp.Height);
		if (count && rects) Once(M_RECTCLEAR, "Clear with rectangles (clears the whole target)");
		if (m_vp.X != 0 || m_vp.Y != 0 || (m_rt && (m_vp.Width != m_rt->Width() || m_vp.Height != m_rt->Height())))
			Once(M_RECTCLEAR, "Clear with a partial viewport (clears the whole target)");
		EndPass();
		if (!m_ds) flags &= ~(D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL);
		m_clear |= flags;
		if (flags & D3DCLEAR_TARGET) m_clearColor = ToColor(color);
		if (flags & D3DCLEAR_ZBUFFER) m_clearZ = z;
		if (flags & D3DCLEAR_STENCIL) m_clearStencil = uint8_t(stencil);
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::SetViewport(const D3DVIEWPORT9* vp)
	{
		if (!vp) return D3DERR_INVALIDCALL;
		m_vp = *vp;
		m_tr.SetViewport(float(vp->X), float(vp->Y), float(vp->Width), float(vp->Height), vp->MinZ, vp->MaxZ);
		if (m_inPass) m_cmd->SetViewport(GpuViewport());
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::SetScissorRect(const RECT* r)
	{
		if (!r) return D3DERR_INVALIDCALL;
		m_scissor = *r;
		if (m_inPass) m_cmd->SetScissor(GpuScissor());
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::SetTransform(D3DTRANSFORMSTATETYPE t, const D3DMATRIX* m)
	{
		if (!m) return D3DERR_INVALIDCALL;
		m_transforms[uint32_t(t)] = *m;
		m_tr.SetTransform(uint32_t(t), &m->_11);
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::GetTransform(D3DTRANSFORMSTATETYPE t, D3DMATRIX* m)
	{
		if (!m) return D3DERR_INVALIDCALL;
		auto it = m_transforms.find(uint32_t(t));
		if (it != m_transforms.end()) { *m = it->second; return D3D_OK; }
		std::memset(m, 0, sizeof(*m));
		m->_11 = m->_22 = m->_33 = m->_44 = 1.0f;
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::SetTexture(DWORD stage, IDirect3DBaseTexture9* t)
	{
		if (stage >= ff::kMaxStages) return D3D_OK;
		Texture9* tex = nullptr;
		if (t && t->GetType() == D3DRTYPE_TEXTURE) tex = static_cast<Texture9*>(static_cast<IDirect3DTexture9*>(t));
		else if (t) Once(M_FORMAT, "cube or volume texture");
		Set(m_tex[stage], tex);
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::GetTexture(DWORD stage, IDirect3DBaseTexture9** out)
	{
		if (!out) return D3DERR_INVALIDCALL;
		*out = stage < ff::kMaxStages ? m_tex[stage] : nullptr;
		if (*out) (*out)->AddRef();
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::SetStreamSource(UINT stream, IDirect3DVertexBuffer9* vb, UINT offset, UINT stride)
	{
		if (stream != 0 || offset != 0) { Once(M_STREAM, "vertex stream > 0 or stream offset"); if (stream != 0) return D3D_OK; }
		Set(m_vb, static_cast<VertexBuffer9*>(vb));
		m_stride = stride;
		return D3D_OK;
	}

	void Device9::EnsurePass()
	{
		if (m_inPass) return;
		if (m_shadowCast >= 0) { BeginShadowPass(false); return; }
		UINT pixelW, pixelH;
		PixelSize(pixelW, pixelH);
		if (m_rt == m_back && m_backTex &&
			(m_backTex->Desc().width != (std::max)(1u, pixelW) || m_backTex->Desc().height != (std::max)(1u, pixelH)))
			if (!CreateTargets()) Log("d3d9bridge: pixel-size targets: %s", m_dev->LastError().c_str());
		CommandList& c = Cmd();
		rhi::Texture* color = m_rt ? m_rt->ColorTarget() : m_backTex.get();
		rhi::Texture* depth = m_ds ? m_ds->DepthTarget() : nullptr;
		if (m_rt == m_back && ActiveMsaa()) color = ActiveMsaa();
		if (m_rt != m_back && m_msaaTex && m_ds == m_autoDepth) depth = m_offscreenDepthTex.get();
		if (depth && depth->Desc().sampleCount != color->Desc().sampleCount) depth = nullptr;
		if (depth && (depth->Desc().width < color->Desc().width || depth->Desc().height < color->Desc().height))
			depth = nullptr;   // D3D9 allows a bigger depth buffer only
		RenderPassDesc p;
		p.color[0].target = color;
		if (ActiveMsaa() && color == ActiveMsaa()) p.color[0].resolveTarget = ActiveBack();
		p.color[0].load = (m_clear & D3DCLEAR_TARGET) ? LoadOp::Clear : LoadOp::Load;
		p.color[0].clear = m_clearColor;
		if (depth)
		{
			p.hasDepth = true;
			p.depth.target = depth;
			p.depth.load = (m_clear & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) ? LoadOp::Clear : LoadOp::Load;
			p.depth.store = StoreOp::Store;
			p.depth.clearDepth = m_clearZ;
			p.depth.clearStencil = m_clearStencil;
		}
		m_clear = 0;
		const bool rtHasAlpha = m_rt->Format() != D3DFMT_X8R8G8B8;
		m_tr.SetTargetFormats(color->Desc().format, depth ? depth->Desc().format : Format::Unknown, depth != nullptr, rtHasAlpha);
		m_passSamples = color->Desc().sampleCount;
		c.BeginRenderPass(p);
		m_inPass = true;
		m_drawn = true;
		c.SetViewport(GpuViewport());
		c.SetScissor(GpuScissor());
	}

	Pipeline* Device9::GetPipeline(ff::FFTranslator& tr, uint32_t primType, uint8_t samples, int kind)
	{
		ff::PipelineKey k = tr.Key(primType);
		k.sampleCount = samples;
		if (k.layout == ff::kLayoutInvalid) { Once(M_FVF, "vertex format (FVF)"); return nullptr; }
		if (kind == 2)
		{
			// shadow caster: depth into the R32F atlas, both sides, no blending
			k.blendEnable = 0;
			k.srcBlend = k.srcBlendAlpha = uint8_t(Blend::One);
			k.dstBlend = k.dstBlendAlpha = uint8_t(Blend::Zero);
			k.blendOp = k.blendOpAlpha = uint8_t(BlendOp::Add);
			k.writeMask = 0xF;
			k.fill = uint8_t(FillMode::Solid);
			k.hasDepth = 1; k.depthTest = 1; k.depthWrite = 1;
			k.depthFunc = uint8_t(CompareFunc::LessEqual);
			k.stencil = k.stencilFunc = k.stencilFail = k.stencilDepthFail = k.stencilPass = 0;
			k.stencilRead = k.stencilWrite = 0xFF;
			k.cull = uint8_t(CullMode::None);
			k.scissor = 0;
			k.colorFormat = uint8_t(Format::R32_Float);
			k.depthFormat = uint8_t(Format::D16_UNorm);
			k.sampleCount = 1;
			k.depthBias = 0; k.slopeScaledDepthBias = 0;
		}
		const uint64_t h = k.Hash() ^ (uint64_t(kind) * 0x9E3779B97F4A7C15ull);
		auto it = m_pipelines.find(h);
		if (it != m_pipelines.end()) return it->second.get();
		PipelineDesc pd;
		ff::ToPipelineDesc(k, pd);
		if (kind == 1) pd.ffShadowReceiver = true;
		if (kind == 2) { pd.ffPixelKey = 48; pd.debugName = "d3d9 shadow caster"; }
		auto p = m_dev->CreatePipeline(pd);
		if (!p) { Log("d3d9bridge: pipeline: %s", m_dev->LastError().c_str()); return nullptr; }
		return (m_pipelines[h] = std::move(p)).get();
	}

	Sampler* Device9::GetSampler(ff::FFTranslator& tr, uint32_t stage)
	{
		const ff::SamplerKey k = tr.Sampler(stage);
		auto& s = m_samplers[k.Hash()];
		if (!s) { SamplerDesc sd; ff::ToSamplerDesc(k, sd); s = m_dev->CreateSampler(sd); }
		return s.get();
	}

	bool Device9::Prepare(D3DPRIMITIVETYPE pt, UINT stride)
	{
		if (m_vs || m_ps) { Once(M_SHADER, "vertex/pixel shaders (draw skipped)"); return false; }
		if (m_shadowCast >= 0) return PrepareShadowCaster(pt, stride);
		EnsurePass();
		const bool receive = m_shadowReceive && m_shadowReady && m_shadowMap &&
			!(m_tr.Key(uint32_t(pt)).layout & ff::kLayoutRHW);
		Pipeline* p = GetPipeline(m_tr, uint32_t(pt), m_passSamples, receive ? 1 : 0);
		if (!p) return false;
		if (ff::GetLayout(m_tr.Key(uint32_t(pt)).layout).stride != stride) { Once(M_STRIDE, "stream stride other than the FVF size"); return false; }
		CommandList& c = *m_cmd;
		if (m_trace)
		{
			const auto& k = m_tr.Key(uint32_t(pt));
			const rhi::Texture* rt = m_rt ? m_rt->ColorTarget() : nullptr;
			std::fprintf(m_trace, "draw pt=%d rt=%ux%u vp=%lu,%lu %lux%lu z=%d/%d blend=%d %d>%d alphaT=%d cull=%d scis=%d [%ld,%ld,%ld,%ld] fvf=%lx stride=%u stages=%d tex0=%ux%u tex1=%ux%u op0=%u/%u op1=%u/%u tci0=%x ttf0=%u tci1=%x ttf1=%u addr1=%u/%u arg0=%u,%u/%u,%u tf=%08x\n",
				int(pt), rt ? rt->Desc().width : 0, rt ? rt->Desc().height : 0, m_vp.X, m_vp.Y, m_vp.Width, m_vp.Height,
				k.depthTest, k.depthWrite, k.blendEnable, k.srcBlend, k.dstBlend, int(m_tr.RenderState(dx9::RS_ALPHATESTENABLE)), k.cull, k.scissor,
				m_scissor.left, m_scissor.top, m_scissor.right, m_scissor.bottom, m_fvf, stride, k.stages,
				m_tex[0] && m_tex[0]->Gpu() ? m_tex[0]->Gpu()->Desc().width : 0, m_tex[0] && m_tex[0]->Gpu() ? m_tex[0]->Gpu()->Desc().height : 0,
				m_tex[1] && m_tex[1]->Gpu() ? m_tex[1]->Gpu()->Desc().width : 0, m_tex[1] && m_tex[1]->Gpu() ? m_tex[1]->Gpu()->Desc().height : 0,
				m_tss[0][1], m_tss[0][4], m_tss[1][1], m_tss[1][4], m_tss[0][11], m_tss[0][24], m_tss[1][11], m_tss[1][24], m_samp[1][1], m_samp[1][2],
				m_tss[0][2], m_tss[0][3], m_tss[0][5], m_tss[0][6], unsigned(m_tr.RenderState(dx9::RS_TEXTUREFACTOR)));
		}
		c.SetPipeline(p);
		const auto& t = m_tr.Transforms(); c.UpdateBuffer(m_cbT.get(), &t, sizeof(t));
		const auto& s = m_tr.State(); c.UpdateBuffer(m_cbS.get(), &s, sizeof(s));
		c.SetUniforms(BindGroup::Object, m_cbT.get());
		c.SetUniforms(BindGroup::Material, m_cbS.get());
		for (uint32_t i = 0; i < kMaxTextureStages; ++i)
		{
			c.SetTexture(BindGroup::Material, i, m_tex[i] ? m_tex[i]->Resolve(c) : nullptr);
			c.SetSampler(BindGroup::Material, i, GetSampler(m_tr, i));
		}
		if (receive)
		{
			c.SetUniforms(BindGroup::Frame, m_cbShadow.get());
			c.SetTexture(BindGroup::Material, 3, m_shadowMap.get());
			c.SetSampler(BindGroup::Material, 3, m_shadowSampler.get());
		}
		return true;
	}

	// ======================================================================
	// m2mp: sun shadows (D3D9Bridge.h)
	bool Device9::ShadowSupported()
	{
		if (m_shadowSupport < 0)
		{
			m_shadowSupport = m_dev->HasShaderVariant(1, 48) && m_dev->HasShaderVariant(1, 33) &&
				m_dev->HasShaderVariant(1, 35) && m_dev->HasShaderVariant(0, 0x100u | 0x12u) ? 1 : 0;
			if (m_shadowSupport)
			{
				BufferDesc ub; ub.usage = BufferUsage::Uniform; ub.memory = MemoryUsage::Dynamic;
				ub.size = sizeof(ShadowCB); ub.debugName = "d3d9 shadow constants";
				m_cbShadow = m_dev->CreateBuffer(ub);
				SamplerDesc sd;
				sd.minFilter = sd.magFilter = sd.mipFilter = Filter::Point;
				sd.u = sd.v = sd.w = AddressMode::Clamp;
				sd.maxLod = 0.0f;
				m_shadowSampler = m_dev->CreateSampler(sd);
				if (!m_cbShadow || !m_shadowSampler) m_shadowSupport = 0;
			}
			Log("d3d9bridge: sun shadows %s", m_shadowSupport ? "available" : "not in the shader pack");
		}
		return m_shadowSupport == 1;
	}

	void Device9::BeginShadowPass(bool clear)
	{
		CommandList& c = Cmd();
		RenderPassDesc p;
		p.color[0].target = m_shadowMap.get();
		// the colour keeps the other cascade (it may be kept from an earlier
		// frame); the game resets this cascade's part with a quad at the far
		// plane (CMapOutdoor::BeginSunShadowCascade). Depth only lives per cascade.
		p.color[0].load = LoadOp::Load;
		p.color[0].clear = { 1, 1, 1, 1 };
		p.hasDepth = true;
		p.depth.target = m_shadowDepth.get();
		p.depth.load = clear ? LoadOp::Clear : LoadOp::Load;
		p.depth.store = StoreOp::Store;
		p.depth.clearDepth = 1.0f;
		c.BeginRenderPass(p);
		m_inPass = true;
		m_drawn = true;
		m_passSamples = 1;
		const float x = float(m_shadowCast) * float(m_shadowSize), sz = float(m_shadowSize);
		c.SetViewport(rhi::Viewport{ x, 0, sz, sz, 0, 1 });
		c.SetScissor(rhi::Rect{ int32_t(x), 0, int32_t(x + sz), int32_t(sz) });
	}

	bool Device9::BeginShadowCascade(int cascade, uint32_t size)
	{
		if (cascade < 0 || cascade > 1 || size < 256 || size > 8192 || !ShadowSupported()) return false;
		if (!m_shadowMap || m_shadowSize != size)
		{
			FlushClear();
			Bury(std::move(m_shadowMap)); Bury(std::move(m_shadowDepth));
			TextureDesc td; td.width = size * 2; td.height = size;
			td.format = Format::R32_Float; td.usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
			td.debugName = "d3d9 shadow atlas";
			m_shadowMap = m_dev->CreateTexture(td);
			td.format = Format::D16_UNorm; td.usage = TextureUsage::DepthStencil; td.debugName = "d3d9 shadow depth";
			m_shadowDepth = m_dev->CreateTexture(td);
			if (!m_shadowMap || !m_shadowDepth)
			{
				Log("d3d9bridge: shadow atlas %ux%u: %s", size * 2, size, m_dev->LastError().c_str());
				m_shadowMap.reset(); m_shadowDepth.reset(); m_shadowSupport = 0;
				return false;
			}
			m_shadowSize = size;
		}
		FlushClear();   // a pending clear belongs to the scene targets
		m_shadowCast = cascade;
		m_shadowReady = false;
		BeginShadowPass(true);
		return true;
	}

	void Device9::EndShadowCascade()
	{
		if (m_shadowCast < 0) return;
		EndPass();
		m_shadowCast = -1;
	}

	bool Device9::PrepareShadowCaster(D3DPRIMITIVETYPE pt, UINT stride)
	{
		if (pt != D3DPT_TRIANGLELIST && pt != D3DPT_TRIANGLESTRIP) return false;
		const ff::PipelineKey& key = m_tr.Key(uint32_t(pt));
		if (key.layout == ff::kLayoutInvalid || (key.layout & ff::kLayoutRHW)) return false;
		if (ff::GetLayout(key.layout).stride != stride) { Once(M_STRIDE, "stream stride other than the FVF size"); return false; }
		if (!m_inPass) BeginShadowPass(false);
		Pipeline* p = GetPipeline(m_tr, uint32_t(pt), 1, 2);
		if (!p) return false;
		CommandList& c = *m_cmd;
		c.SetPipeline(p);
		ff::FFTransformsCB t = m_tr.Transforms();
		t.halfPixel = {};
		c.UpdateBuffer(m_cbT.get(), &t, sizeof(t));
		const auto& s = m_tr.State(); c.UpdateBuffer(m_cbS.get(), &s, sizeof(s));
		c.SetUniforms(BindGroup::Object, m_cbT.get());
		c.SetUniforms(BindGroup::Material, m_cbS.get());
		c.SetTexture(BindGroup::Material, 0, m_tex[0] ? m_tex[0]->Resolve(c) : nullptr);
		c.SetSampler(BindGroup::Material, 0, GetSampler(m_tr, 0));
		return true;
	}

	void Device9::SetShadowReceiver(const ShadowParams* p)
	{
		m_shadowReady = p && m_shadowMap && m_cbShadow && m_shadowSize;
		if (!m_shadowReady) return;
		ShadowCB cb{};
		auto put = [](ff::Float4x4& dst, const float* m)   // transposed, like FFTranslator::SetMatrix
		{
			for (int r = 0; r < 4; ++r) for (int col = 0; col < 4; ++col) dst.m[col * 4 + r] = m[r * 4 + col];
		};
		put(cb.mat0, p->matrix[0]);
		put(cb.mat1, p->matrix[1]);
		cb.params = { std::clamp(p->strength, 0.0f, 1.0f), 1.0f / float(m_shadowSize), p->filter, p->unlitShare };
		cb.bias = { p->depthBias[0], p->depthBias[1], p->normalOffset[0], p->normalOffset[1] };
		cb.light = { p->toLight[0], p->toLight[1], p->toLight[2], p->edgeBand };
		cb.fade = { p->fadeStart, 1.0f / (std::max)(p->fadeEnd - p->fadeStart, 1.0f), 0.0f, 0.0f };
		cb.origin = { p->origin[0], p->origin[1], p->origin[2], 0.0f };
		if (m_cmd) m_cmd->UpdateBuffer(m_cbShadow.get(), &cb, sizeof(cb));
		else Cmd().UpdateBuffer(m_cbShadow.get(), &cb, sizeof(cb));
	}

	HRESULT Device9::DrawVertices(D3DPRIMITIVETYPE pt, UINT prims, const uint8_t* v, UINT stride)
	{
		if (pt == D3DPT_TRIANGLEFAN) { ExpandFanVertices(v, stride, prims, m_tmpV); v = m_tmpV.data(); pt = D3DPT_TRIANGLELIST; }
		const uint32_t n = ff::FFTranslator::VertexCount(uint32_t(pt), prims);
		if (!n || !Prepare(pt, stride)) return D3D_OK;
		const uint32_t off = m_cmd->UploadDynamic(m_vring.get(), v, n * stride);
		if (off == UINT32_MAX) { m_ringFull |= 1; Once(M_RING, "vertex ring full for this frame"); return D3D_OK; }
		m_cmd->SetVertexBuffer(0, m_vring.get(), off);
		m_cmd->Draw(n, 0);
		return D3D_OK;
	}

	HRESULT Device9::DrawIndexed(D3DPRIMITIVETYPE pt, UINT prims, const uint8_t* idx, UINT isz,
		const uint8_t* v, UINT minIndex, UINT numVertices, UINT stride)
	{
		if (pt == D3DPT_TRIANGLEFAN)
		{
			if (isz == 4) ExpandFanIndices(reinterpret_cast<const uint32_t*>(idx), prims, m_tmpI);
			else ExpandFanIndices(reinterpret_cast<const uint16_t*>(idx), prims, m_tmpI);
			idx = m_tmpI.data(); pt = D3DPT_TRIANGLELIST;
		}
		const uint32_t n = ff::FFTranslator::VertexCount(uint32_t(pt), prims);
		if (!n || !numVertices || !Prepare(pt, stride)) return D3D_OK;
		const uint32_t voff = m_cmd->UploadDynamic(m_vring.get(), v + size_t(minIndex) * stride, numVertices * stride);
		const uint32_t ioff = m_cmd->UploadDynamic(m_iring.get(), idx, n * isz);
		if (voff == UINT32_MAX || ioff == UINT32_MAX) { m_ringFull |= (voff == UINT32_MAX ? 1u : 0u) | (ioff == UINT32_MAX ? 2u : 0u); Once(M_RING, "vertex/index ring full for this frame"); return D3D_OK; }
		m_cmd->SetVertexBuffer(0, m_vring.get(), voff);
		m_cmd->SetIndexBuffer(m_iring.get(), isz == 4 ? IndexType::UInt32 : IndexType::UInt16, ioff);
		m_cmd->DrawIndexed(n, 0, -int32_t(minIndex));
		return D3D_OK;
	}

	HRESULT STDMETHODCALLTYPE Device9::DrawPrimitiveUP(D3DPRIMITIVETYPE pt, UINT prims, const void* data, UINT stride)
	{
		if (!data || !prims) return D3D_OK;
		return DrawVertices(pt, prims, static_cast<const uint8_t*>(data), stride);
	}

	HRESULT STDMETHODCALLTYPE Device9::DrawPrimitive(D3DPRIMITIVETYPE pt, UINT start, UINT prims)
	{
		if (!m_vb || !prims) return D3D_OK;
		const uint32_t n = ff::FFTranslator::VertexCount(uint32_t(pt), prims);
		if ((size_t(start) + n) * m_stride > m_vb->Mem().size()) { Once(M_BOUNDS, "draw outside the vertex buffer"); return D3D_OK; }
		return DrawVertices(pt, prims, m_vb->Mem().data() + size_t(start) * m_stride, m_stride);
	}

	HRESULT STDMETHODCALLTYPE Device9::DrawIndexedPrimitive(D3DPRIMITIVETYPE pt, INT base, UINT minIndex, UINT numVertices, UINT startIndex, UINT prims)
	{
		if (!m_vb || !m_ib || !prims) return D3D_OK;
		const UINT isz = m_ib->IndexSize();
		const uint32_t n = ff::FFTranslator::VertexCount(uint32_t(pt), prims);
		const int64_t first = int64_t(base);
		if ((size_t(startIndex) + n) * isz > m_ib->Mem().size() || first < 0 ||
			(size_t(first) + minIndex + numVertices) * m_stride > m_vb->Mem().size())
		{ Once(M_BOUNDS, "draw outside the vertex/index buffer"); return D3D_OK; }
		return DrawIndexed(pt, prims, m_ib->Mem().data() + size_t(startIndex) * isz, isz,
			m_vb->Mem().data() + size_t(first) * m_stride, minIndex, numVertices, m_stride);
	}

	HRESULT STDMETHODCALLTYPE Device9::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE pt, UINT minIndex, UINT numVertices, UINT prims,
		const void* indices, D3DFORMAT fmt, const void* data, UINT stride)
	{
		if (!indices || !data || !prims) return D3D_OK;
		return DrawIndexed(pt, prims, static_cast<const uint8_t*>(indices), fmt == D3DFMT_INDEX32 ? 4 : 2,
			static_cast<const uint8_t*>(data), minIndex, numVertices, stride);
	}

	// ======================================================================
	// m2mp: resolution scaling and sharpening of the 3D world (D3D9Bridge.h).
	// Between BeginWorld and EndWorld the device back buffer (and the automatic
	// depth buffer) are scene targets of scale x the pixel size; EndWorld draws
	// them onto the real back buffer with the post shaders of the pack: at
	// reduced resolution the FSR-1-like upscaler (key 17, EASU) into a
	// full-size target, then the CAS sharpening (key 16) onto the back buffer;
	// without key 17 or with the upscaler off CAS scales up bilinearly itself.
	// The UI is drawn afterwards at full resolution.
	bool Device9::SceneTargets(uint32_t w, uint32_t h)
	{
		const uint8_t samples = m_msaaTex ? m_msaaTex->Desc().sampleCount : 1;
		if (m_sceneTex && m_sceneTex->Desc().width == w && m_sceneTex->Desc().height == h &&
			(m_sceneMsaa ? m_sceneMsaa->Desc().sampleCount : 1) == samples &&
			(m_sceneDepth != nullptr) == (m_pp.EnableAutoDepthStencil != FALSE))
			return true;
		Bury(std::move(m_sceneTex)); Bury(std::move(m_sceneMsaa)); Bury(std::move(m_sceneDepth));
		TextureDesc td; td.format = Format::BGRA8_UNorm; td.usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
		td.width = w; td.height = h; td.debugName = "d3d9 scene";
		m_sceneTex = m_dev->CreateTexture(td);
		if (samples > 1)
		{
			td.usage = TextureUsage::RenderTarget; td.sampleCount = samples; td.debugName = "d3d9 scene msaa";
			m_sceneMsaa = m_dev->CreateTexture(td);
		}
		if (m_pp.EnableAutoDepthStencil)
		{
			td.format = Format::D24_UNorm_S8_UInt; td.usage = TextureUsage::DepthStencil; td.sampleCount = samples;
			td.debugName = "d3d9 scene depth";
			m_sceneDepth = m_dev->CreateTexture(td);
		}
		if (!m_sceneTex || (samples > 1 && !m_sceneMsaa) || (m_pp.EnableAutoDepthStencil && !m_sceneDepth))
		{
			m_sceneTex.reset(); m_sceneMsaa.reset(); m_sceneDepth.reset();
			return false;
		}
		return true;
	}

	Pipeline* Device9::PostPipeline(uint8_t key, uint8_t samples)
	{
		auto& pl = m_casPipes[uint16_t(key << 8 | samples)];
		if (pl) return pl.get();
		m_casTr.SetRenderState(dx9::RS_ZENABLE, 0);
		m_casTr.SetRenderState(dx9::RS_ZWRITEENABLE, 0);
		m_casTr.SetRenderState(dx9::RS_CULLMODE, dx9::CULL_NONE);
		m_casTr.SetRenderState(dx9::RS_LIGHTING, 0);
		m_casTr.SetRenderState(dx9::RS_ALPHABLENDENABLE, 0);
		m_casTr.SetRenderState(dx9::RS_FOGENABLE, 0);
		m_casTr.SetTextureStageState(0, dx9::TSS_COLOROP, dx9::TOP_SELECTARG1);
		m_casTr.SetTextureStageState(0, dx9::TSS_COLORARG1, dx9::TA_TEXTURE);
		m_casTr.SetTextureStageState(0, dx9::TSS_ALPHAOP, dx9::TOP_SELECTARG1);
		m_casTr.SetTextureStageState(0, dx9::TSS_ALPHAARG1, dx9::TA_TEXTURE);
		m_casTr.SetTextureStageState(0, dx9::TSS_TEXCOORDINDEX, 0);
		m_casTr.SetTextureStageState(1, dx9::TSS_COLOROP, dx9::TOP_DISABLE);
		m_casTr.SetTextureStageState(1, dx9::TSS_ALPHAOP, dx9::TOP_DISABLE);
		m_casTr.SetTextureStageState(1, dx9::TSS_TEXCOORDINDEX, 1);   // uv1 = texel size
		m_casTr.SetSamplerState(0, dx9::SAMP_MINFILTER, dx9::TEXF_LINEAR);
		m_casTr.SetSamplerState(0, dx9::SAMP_MAGFILTER, dx9::TEXF_LINEAR);
		m_casTr.SetSamplerState(0, dx9::SAMP_MIPFILTER, dx9::TEXF_NONE);
		m_casTr.SetSamplerState(0, dx9::SAMP_ADDRESSU, dx9::TADDRESS_CLAMP);
		m_casTr.SetSamplerState(0, dx9::SAMP_ADDRESSV, dx9::TADDRESS_CLAMP);
		m_casTr.SetFVF(dx9::FVF_XYZRHW | (2 << dx9::FVF_TEXCOUNT_SHIFT));
		m_casTr.SetTargetFormats(Format::BGRA8_UNorm, Format::Unknown, false);
		ff::PipelineKey k = m_casTr.Key(dx9::PT_TRIANGLESTRIP);
		k.sampleCount = samples;
		if (k.layout == ff::kLayoutInvalid) return nullptr;
		PipelineDesc pd;
		ff::ToPipelineDesc(k, pd);
		pd.ffPixelKey = key;
		pd.debugName = key == 17 ? "d3d9 easu" : "d3d9 cas";
		pl = m_dev->CreatePipeline(pd);
		if (!pl) Log("d3d9bridge: post pass %u not available (shader pack without key %u?): %s", key, key, m_dev->LastError().c_str());
		return pl.get();
	}

	// one full-screen pass of a post shader: src (uv1 = its texel size) onto
	// target, resolved into resolve when target is multisampled; strength 0..255
	// goes to the shader as the texture factor's alpha
	void Device9::DrawPost(Pipeline* pl, rhi::Texture* src, rhi::Texture* target, rhi::Texture* resolve, uint32_t strength)
	{
		CommandList& c = Cmd();
		RenderPassDesc p;
		p.color[0].target = target;
		p.color[0].resolveTarget = resolve;
		p.color[0].load = LoadOp::DontCare;
		c.BeginRenderPass(p);
		const float w = float(target->Desc().width), h = float(target->Desc().height);
		m_casTr.SetViewport(0, 0, w, h, 0, 1);
		c.SetViewport(m_casTr.GetViewport());
		c.SetScissor(rhi::Rect{ 0, 0, int32_t(w), int32_t(h) });
		m_casTr.SetRenderState(dx9::RS_TEXTUREFACTOR, (strength << 24) | 0xffffff);
		struct V { float x, y, z, rhw, u, v, tu, tv; };
		const float tu = 1.0f / float(src->Desc().width), tv = 1.0f / float(src->Desc().height);
		const V q[4] = { { -0.5f, -0.5f, 0, 1, 0, 0, tu, tv }, { w - 0.5f, -0.5f, 0, 1, 1, 0, tu, tv },
			{ -0.5f, h - 0.5f, 0, 1, 0, 1, tu, tv }, { w - 0.5f, h - 0.5f, 0, 1, 1, 1, tu, tv } };
		c.SetPipeline(pl);
		const auto& t = m_casTr.Transforms(); c.UpdateBuffer(m_cbT.get(), &t, sizeof(t));
		const auto& st = m_casTr.State(); c.UpdateBuffer(m_cbS.get(), &st, sizeof(st));
		c.SetUniforms(BindGroup::Object, m_cbT.get());
		c.SetUniforms(BindGroup::Material, m_cbS.get());
		c.SetTexture(BindGroup::Material, 0, src);
		c.SetSampler(BindGroup::Material, 0, GetSampler(m_casTr, 0));
		c.SetTexture(BindGroup::Material, 1, nullptr);
		c.SetSampler(BindGroup::Material, 1, GetSampler(m_casTr, 1));
		const uint32_t off = c.UploadDynamic(m_vring.get(), q, sizeof(q));
		if (off != UINT32_MAX) { c.SetVertexBuffer(0, m_vring.get(), off); c.Draw(4, 0); }
		c.EndRenderPass();
	}

	void Device9::BeginWorld()
	{
		if (m_scene || m_casFailed || !m_backTex || m_rt != m_back) return;
		const float scale = std::clamp(g_renderScale, 0.25f, 1.0f);
		if (scale > 0.999f && g_sharpen <= 0.001f) return;
		const uint8_t samples = m_msaaTex ? m_msaaTex->Desc().sampleCount : 1;
		if (!PostPipeline(16, samples)) { m_casFailed = true; return; }
		const uint32_t w = (std::max)(1u, uint32_t(std::lround(m_backTex->Desc().width * scale)));
		const uint32_t h = (std::max)(1u, uint32_t(std::lround(m_backTex->Desc().height * scale)));
		if (!SceneTargets(w, h)) { Log("d3d9bridge: scene targets %ux%u: %s", w, h, m_dev->LastError().c_str()); m_casFailed = true; return; }
		// a clear still pending belongs to the scene; nothing drawn on the
		// back buffer before survives the upscaling pass anyway
		EndPass();
		if (!(m_clear & D3DCLEAR_TARGET)) { m_clear |= D3DCLEAR_TARGET; m_clearColor = { 0, 0, 0, 1 }; }
		if (m_ds && !(m_clear & D3DCLEAR_ZBUFFER)) { m_clear |= D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL; m_clearZ = 1.0f; m_clearStencil = 0; }
		m_scene = true;
	}

	void Device9::EndWorld()
	{
		if (!m_scene) return;
		if (m_clear) EnsurePass();
		EndPass();
		m_scene = false;
		rhi::Texture* src = m_sceneTex.get();
		rhi::Texture* target = m_msaaTex ? m_msaaTex.get() : m_backTex.get();
		rhi::Texture* resolve = m_msaaTex ? m_backTex.get() : nullptr;
		Pipeline* cas = PostPipeline(16, target->Desc().sampleCount);
		if (!src || !cas) return;
		const uint32_t strength = uint32_t(std::clamp(g_sharpen, 0.0f, 1.0f) * 255.0f + 0.5f);
		const uint32_t w = m_backTex->Desc().width, h = m_backTex->Desc().height;
		Pipeline* easu = nullptr;
		if (g_easu && !m_easuFailed && (src->Desc().width < w || src->Desc().height < h))
		{
			easu = strength ? PostPipeline(17, 1) : PostPipeline(17, target->Desc().sampleCount);
			if (!easu) m_easuFailed = true;
		}
		if (easu && strength)
		{
			// EASU into a full-size target, CAS from there at 1:1
			if (!m_upTex || m_upTex->Desc().width != w || m_upTex->Desc().height != h)
			{
				Bury(std::move(m_upTex));
				TextureDesc td; td.format = Format::BGRA8_UNorm; td.usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
				td.width = w; td.height = h; td.debugName = "d3d9 upscaled";
				m_upTex = m_dev->CreateTexture(td);
			}
			if (m_upTex)
			{
				DrawPost(easu, src, m_upTex.get(), nullptr, 0);
				DrawPost(cas, m_upTex.get(), target, resolve, strength);
			}
			else
				DrawPost(cas, src, target, resolve, strength);
		}
		else if (easu)
			DrawPost(easu, src, target, resolve, 0);
		else
			DrawPost(cas, src, target, resolve, strength);
		m_drawn = true;
		// the UI follows on the full-size targets; their depth was not cleared this frame
		if (m_ds) { m_clear |= D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL; m_clearZ = 1.0f; m_clearStencil = 0; }
	}

	void Device9::Blit()
	{
		CommandList& c = Cmd();
		RenderPassDesc p;
		p.color[0].target = nullptr;               // swapchain
		p.color[0].load = LoadOp::Clear;
		p.color[0].clear = { 0, 0, 0, 1 };
		c.BeginRenderPass(p);
		const rhi::Texture* back = m_swap->BackBuffer();
		const float w = float(back->Desc().width), h = float(back->Desc().height);
		if (w > 0 && h > 0)
		{
			m_blitTr.SetViewport(0, 0, w, h, 0, 1);
			c.SetViewport(m_blitTr.GetViewport());
			struct V { float x, y, z, rhw, u, v; };
			float x0 = 0, y0 = 0, x1 = w, y1 = h;
#ifndef _WIN32
			if (SDL_GetWindowFlags(m_window) & SDL_WINDOW_FULLSCREEN)
			{
				int windowW = 0, windowH = 0;
				SDL_GetWindowSize(m_window, &windowW, &windowH);
				const Platform::FullscreenLayout area = Platform::GetFullscreenLayout(
					int(m_pp.BackBufferWidth), int(m_pp.BackBufferHeight), windowW, windowH);
				if (windowW > 0 && windowH > 0)
				{
					x0 = area.x * w / windowW; y0 = area.y * h / windowH;
					x1 = (area.x + area.w) * w / windowW;
					y1 = (area.y + area.h) * h / windowH;
				}
			}
#endif
			const V q[4] = { { x0 - 0.5f, y0 - 0.5f, 0, 1, 0, 0 }, { x1 - 0.5f, y0 - 0.5f, 0, 1, 1, 0 },
				{ x0 - 0.5f, y1 - 0.5f, 0, 1, 0, 1 }, { x1 - 0.5f, y1 - 0.5f, 0, 1, 1, 1 } };
			if (Pipeline* pl = GetPipeline(m_blitTr, dx9::PT_TRIANGLESTRIP))
			{
				c.SetPipeline(pl);
				const auto& t = m_blitTr.Transforms(); c.UpdateBuffer(m_cbT.get(), &t, sizeof(t));
				const auto& s = m_blitTr.State(); c.UpdateBuffer(m_cbS.get(), &s, sizeof(s));
				c.SetUniforms(BindGroup::Object, m_cbT.get());
				c.SetUniforms(BindGroup::Material, m_cbS.get());
				c.SetTexture(BindGroup::Material, 0, m_backTex.get());
				c.SetSampler(BindGroup::Material, 0, GetSampler(m_blitTr, 0));
				c.SetTexture(BindGroup::Material, 1, nullptr);
				c.SetSampler(BindGroup::Material, 1, GetSampler(m_blitTr, 1));
				const uint32_t off = c.UploadDynamic(m_vring.get(), q, sizeof(q));
				if (off != UINT32_MAX) { c.SetVertexBuffer(0, m_vring.get(), off); c.Draw(4, 0); }
			}
		}
		c.EndRenderPass();
	}

	void Device9::GrowRings()
	{
		const uint32_t kMax = 256u << 20;
		for (int i = 0; i < 2; ++i)
		{
			if (!(m_ringFull & (1u << i)))
				continue;
			std::unique_ptr<Buffer>& ring = i == 0 ? m_vring : m_iring;
			const uint32_t size = uint32_t(ring->Desc().size);
			if (size >= kMax)
				continue;
			BufferDesc rb; rb.memory = MemoryUsage::Dynamic;
			rb.usage = i == 0 ? BufferUsage::Vertex : BufferUsage::Index;
			rb.size = size * 2;
			rb.debugName = i == 0 ? "d3d9 vertex ring" : "d3d9 index ring";
			std::unique_ptr<Buffer> bigger = m_dev->CreateBuffer(rb);
			if (!bigger)
				continue;
			ring = std::move(bigger);	// the old one: released by the device once the GPU is done
			Log("d3d9bridge: %s ring grown to %u MB", i == 0 ? "vertex" : "index", unsigned(rb.size >> 20));
		}
		m_ringFull = 0;
	}

	HRESULT STDMETHODCALLTYPE Device9::PresentEx(const RECT*, const RECT*, HWND, const RGNDATA*, DWORD)
	{
		if (m_clear) EnsurePass();
		EndPass();
		if (m_drawn)
		{
			Blit();
			m_dev->EndFrame();
			m_cmd = nullptr;
			m_swap->Present();
			m_drawn = false;
		}
		m_graveyard.clear();
		if (m_ringFull && !m_cmd)
			GrowRings();
		++m_frame;
		if (m_trace) { std::fclose(m_trace); m_trace = nullptr; Log("d3d9bridge: frame %u traced to bridge_trace.txt", m_frame); }
		if (m_traceFrame && m_frame + 1 == m_traceFrame) m_trace = std::fopen("bridge_trace.txt", "w");
		if (std::find(m_shotFrames.begin(), m_shotFrames.end(), m_frame) != m_shotFrames.end())
		{
			std::vector<uint8_t> rgba;
			char path[64];
			std::snprintf(path, sizeof(path), "screenshot/sdlgpu_frame%u.bmp", m_frame);
			SDL_CreateDirectory("screenshot");
			if (m_dev->ReadTexture(m_backTex.get(), rgba) && WriteBmp(path, rgba, m_backTex->Desc().width, m_backTex->Desc().height))
				Log("d3d9bridge: frame %u saved to %s", m_frame, path);
		}
		return D3D_OK;
	}

	// ======================================================================
	void SetLog(void (*log)(const char*)) { g_log = log; }

	void SetWorldScaling(float renderScale, float sharpen)
	{
		g_renderScale = renderScale;
		g_sharpen = sharpen;
	}

	void SetWorldUpscaler(bool easu)
	{
		g_easu = easu;
	}

	void BeginWorld(IDirect3DDevice9* dev)
	{
		if (g_liveDevice && static_cast<IDirect3DDevice9*>(g_liveDevice) == dev) g_liveDevice->BeginWorld();
	}

	void EndWorld(IDirect3DDevice9* dev)
	{
		if (g_liveDevice && static_cast<IDirect3DDevice9*>(g_liveDevice) == dev) g_liveDevice->EndWorld();
	}

	static Device9* Live(IDirect3DDevice9* dev)
	{
		return g_liveDevice && static_cast<IDirect3DDevice9*>(g_liveDevice) == dev ? g_liveDevice : nullptr;
	}

	bool ShadowsAvailable(IDirect3DDevice9* dev) { Device9* d = Live(dev); return d && d->ShadowSupported(); }
	bool BeginShadowCascade(IDirect3DDevice9* dev, int cascade, unsigned size)
	{
		Device9* d = Live(dev);
		return d && d->BeginShadowCascade(cascade, size);
	}
	void EndShadowCascade(IDirect3DDevice9* dev) { if (Device9* d = Live(dev)) d->EndShadowCascade(); }
	void SetShadowReceiver(IDirect3DDevice9* dev, const ShadowParams* params) { if (Device9* d = Live(dev)) d->SetShadowReceiver(params); }
	void SetShadowReceive(IDirect3DDevice9* dev, bool on) { if (Device9* d = Live(dev)) d->SetShadowReceive(on); }
	float GpuFrameMs(IDirect3DDevice9* dev) { Device9* d = Live(dev); return d ? d->GpuFrameMs() : -1.0f; }

	HRESULT Create(IDirect3D9Ex** out)
	{
		if (!out) return D3DERR_INVALIDCALL;
		*out = new Direct3D9;
		return D3D_OK;
	}
}
