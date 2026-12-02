// SPDX-License-Identifier: MIT
// The few D3DX9 functions the client calls outside the D3D9 bridge (Linux/macOS).
// d3dx9.lib is a Windows binary; these follow the documented D3DX behaviour.
#if !defined(_WIN32)
#include <d3dx9.h>

#include <cmath>
#include <cstring>

extern "C" UINT WINAPI D3DXGetFVFVertexSize(DWORD FVF)
{
	UINT size = 0;
	switch (FVF & D3DFVF_POSITION_MASK)
	{
		case D3DFVF_XYZ:    size = 3 * sizeof(float); break;
		case D3DFVF_XYZRHW: size = 4 * sizeof(float); break;
		case D3DFVF_XYZW:   size = 4 * sizeof(float); break;
		case D3DFVF_XYZB1:  size = 4 * sizeof(float); break;
		case D3DFVF_XYZB2:  size = 5 * sizeof(float); break;
		case D3DFVF_XYZB3:  size = 6 * sizeof(float); break;
		case D3DFVF_XYZB4:  size = 7 * sizeof(float); break;
		case D3DFVF_XYZB5:  size = 8 * sizeof(float); break;
		default: break;
	}
	if (FVF & D3DFVF_NORMAL)   size += 3 * sizeof(float);
	if (FVF & D3DFVF_PSIZE)    size += sizeof(float);
	if (FVF & D3DFVF_DIFFUSE)  size += sizeof(DWORD);
	if (FVF & D3DFVF_SPECULAR) size += sizeof(DWORD);

	const UINT texCount = (FVF & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
	for (UINT i = 0; i < texCount; ++i)
	{
		static const UINT s_floats[4] = { 2, 3, 4, 1 }; // D3DFVF_TEXTUREFORMAT2, 3, 4, 1
		size += s_floats[(FVF >> (16 + i * 2)) & 3] * sizeof(float);
	}
	return size;
}

extern "C" D3DXPLANE* WINAPI D3DXPlaneNormalize(D3DXPLANE* pOut, CONST D3DXPLANE* pP)
{
	const float len = std::sqrt(pP->a * pP->a + pP->b * pP->b + pP->c * pP->c);
	if (len > 0.0f)
	{
		pOut->a = pP->a / len; pOut->b = pP->b / len; pOut->c = pP->c / len; pOut->d = pP->d / len;
	}
	else
	{
		pOut->a = pOut->b = pOut->c = pOut->d = 0.0f;
	}
	return pOut;
}

namespace
{
	// bytes of one row unit: a pixel, or a 4x4 block for DXT
	bool FormatLayout(D3DFORMAT fmt, UINT& unitBytes, UINT& unitSize)
	{
		unitSize = 1;
		switch (fmt)
		{
			case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8: case D3DFMT_A8B8G8R8: case D3DFMT_X8B8G8R8:
				unitBytes = 4; return true;
			case D3DFMT_R8G8B8:
				unitBytes = 3; return true;
			case D3DFMT_R5G6B5: case D3DFMT_X1R5G5B5: case D3DFMT_A1R5G5B5: case D3DFMT_A4R4G4B4: case D3DFMT_X4R4G4B4:
				unitBytes = 2; return true;
			case D3DFMT_L8: case D3DFMT_A8:
				unitBytes = 1; return true;
			case D3DFMT_DXT1:
				unitBytes = 8; unitSize = 4; return true;
			case D3DFMT_DXT2: case D3DFMT_DXT3: case D3DFMT_DXT4: case D3DFMT_DXT5:
				unitBytes = 16; unitSize = 4; return true;
			default:
				return false;
		}
	}

	bool IsArgb32(D3DFORMAT fmt) { return fmt == D3DFMT_A8R8G8B8 || fmt == D3DFMT_X8R8G8B8; }
}

// Whole-surface copy as the client uses it (render target to system memory,
// DDS mips): same size, no rectangles, no filtering. Same format, or between
// A8R8G8B8 and X8R8G8B8 (alpha becomes opaque). Anything else is refused.
extern "C" HRESULT WINAPI D3DXLoadSurfaceFromSurface(LPDIRECT3DSURFACE9 pDest, CONST PALETTEENTRY*, CONST RECT* pDestRect,
	LPDIRECT3DSURFACE9 pSrc, CONST PALETTEENTRY*, CONST RECT* pSrcRect, DWORD, D3DCOLOR)
{
	if (!pDest || !pSrc || pDestRect || pSrcRect)
		return D3DERR_INVALIDCALL;
	D3DSURFACE_DESC dd, sd;
	if (FAILED(pDest->GetDesc(&dd)) || FAILED(pSrc->GetDesc(&sd)) || dd.Width != sd.Width || dd.Height != sd.Height)
		return D3DERR_INVALIDCALL;
	const bool sameFormat = dd.Format == sd.Format;
	UINT unitBytes = 0, unitSize = 1;
	if (!(sameFormat || (IsArgb32(dd.Format) && IsArgb32(sd.Format))) || !FormatLayout(sd.Format, unitBytes, unitSize))
		return D3DERR_INVALIDCALL;

	D3DLOCKED_RECT sl, dl;
	if (FAILED(pSrc->LockRect(&sl, nullptr, D3DLOCK_READONLY)))
	{
		// a render target (the back buffer for screenshots) cannot be locked:
		// the device copies it into the CPU surface, as in D3D9
		if (!(sd.Usage & D3DUSAGE_RENDERTARGET))
			return D3DERR_INVALIDCALL;
		IDirect3DDevice9* device = nullptr;
		if (FAILED(pSrc->GetDevice(&device)) || !device)
			return D3DERR_INVALIDCALL;
		const HRESULT hr = device->GetRenderTargetData(pSrc, pDest);
		device->Release();
		return hr;
	}
	if (FAILED(pDest->LockRect(&dl, nullptr, 0)))
	{
		pSrc->UnlockRect();
		return D3DERR_INVALIDCALL;
	}
	const UINT rows = (sd.Height + unitSize - 1) / unitSize;
	const UINT rowBytes = (sd.Width + unitSize - 1) / unitSize * unitBytes;
	const bool setAlpha = !sameFormat && dd.Format == D3DFMT_A8R8G8B8;	// X8 source: undefined alpha
	for (UINT y = 0; y < rows; ++y)
	{
		const BYTE* s = static_cast<const BYTE*>(sl.pBits) + y * sl.Pitch;
		BYTE* d = static_cast<BYTE*>(dl.pBits) + y * dl.Pitch;
		memcpy(d, s, rowBytes);
		if (setAlpha)
			for (UINT x = 0; x < sd.Width; ++x)
				d[x * 4 + 3] = 0xFF;
	}
	pDest->UnlockRect();
	pSrc->UnlockRect();
	return D3D_OK;
}
#endif
