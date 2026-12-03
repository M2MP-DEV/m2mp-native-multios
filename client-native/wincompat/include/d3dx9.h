// SPDX-License-Identifier: MIT
// D3DX9 for engines built on macOS and Linux: the few names outside the maths that the classic client uses, so no
// DirectX SDK header is needed there. Only what the client references is declared.
//
// The maths (D3DXVECTOR3, D3DXMATRIX, D3DXPLANE, ...) are not part of this header. They come from the engine's own
// maths header, which defines __D3DX9MATH_H__; include it first or make it reachable as <d3dx9math.h>. Code that
// needs none of the maths defines M2N_D3DX9_WITHOUT_MATH before including this file.
//
// No D3DX object is created outside Windows: ID3DXBuffer and ID3DXMesh only keep the client's declarations and calls
// compiling. Their method order is not the one of the Windows interfaces and must not be relied on.
//
// Written for this project from the calls in the client's own code; it contains no text, comments or layout of a
// DirectX SDK header.
#ifndef M2N_D3DX9_H
#define M2N_D3DX9_H

#if defined(_WIN32)
#error "wincompat/include/d3dx9.h is for macOS and Linux; on Windows use the DirectX SDK"
#endif

#include <d3d9.h>
#if !defined(__D3DX9MATH_H__) && !defined(M2N_D3DX9_WITHOUT_MATH)
#include <d3dx9math.h>
#endif

#define D3DX_DEFAULT          ((UINT)-1)
#define D3DX_DEFAULT_NONPOW2  ((UINT)-2)
#define D3DX_FROM_FILE        ((UINT)-3)

// image filters (D3DXLoadSurfaceFromSurface, texture loading); the low byte is the filter kind
#define D3DX_FILTER_NONE      0x00000001
#define D3DX_FILTER_POINT     0x00000002
#define D3DX_FILTER_LINEAR    0x00000003
#define D3DX_FILTER_TRIANGLE  0x00000004
#define D3DX_FILTER_BOX       0x00000005
#define D3DX_FILTER_MIRROR_U  0x00010000
#define D3DX_FILTER_MIRROR_V  0x00020000
#define D3DX_FILTER_MIRROR_W  0x00040000
#define D3DX_FILTER_MIRROR    0x00070000
#define D3DX_FILTER_DITHER    0x00080000

struct ID3DXBuffer : public IUnknown
{
	virtual LPVOID STDMETHODCALLTYPE GetBufferPointer() = 0;
	virtual DWORD STDMETHODCALLTYPE GetBufferSize() = 0;
};
typedef ID3DXBuffer* LPD3DXBUFFER;

struct ID3DXMesh : public IUnknown
{
	virtual DWORD STDMETHODCALLTYPE GetNumFaces() = 0;
	virtual DWORD STDMETHODCALLTYPE GetNumVertices() = 0;
	virtual DWORD STDMETHODCALLTYPE GetFVF() = 0;
	virtual HRESULT STDMETHODCALLTYPE GetVertexBuffer(LPDIRECT3DVERTEXBUFFER9* buffer) = 0;
	virtual HRESULT STDMETHODCALLTYPE GetIndexBuffer(LPDIRECT3DINDEXBUFFER9* buffer) = 0;
};
typedef ID3DXMesh* LPD3DXMESH;

#ifdef __cplusplus
extern "C" {
#endif

// bytes per vertex of a flexible vertex format (WinCompatD3DX.cpp)
UINT WINAPI D3DXGetFVFVertexSize(DWORD fvf);

// copies src to dest with conversion and scaling (WinCompatD3DX.cpp); the palettes are not supported
HRESULT WINAPI D3DXLoadSurfaceFromSurface(LPDIRECT3DSURFACE9 dest, const PALETTEENTRY* destPalette,
	const RECT* destRect, LPDIRECT3DSURFACE9 src, const PALETTEENTRY* srcPalette, const RECT* srcRect, DWORD filter,
	D3DCOLOR colorKey);

#ifdef __cplusplus
}
#endif

#endif
