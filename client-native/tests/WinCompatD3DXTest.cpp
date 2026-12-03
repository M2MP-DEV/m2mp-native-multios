// SPDX-License-Identifier: MIT
// wincompat/include/d3dx9.h and WinCompatD3DX.cpp without any DirectX SDK header.
#define M2N_D3DX9_WITHOUT_MATH
#include <d3dx9.h>

#include <cstdio>

static int g_failed = 0;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); ++g_failed; } } while (0)

int main()
{
	CHECK(D3DXGetFVFVertexSize(D3DFVF_XYZ) == 12);
	CHECK(D3DXGetFVFVertexSize(D3DFVF_XYZ | D3DFVF_NORMAL) == 24);
	CHECK(D3DXGetFVFVertexSize(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1) == 24);
	CHECK(D3DXGetFVFVertexSize(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX2) == 40);
	CHECK(D3DXGetFVFVertexSize(D3DFVF_XYZB1 | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE3(0)) == 28);
	CHECK(D3DXLoadSurfaceFromSurface(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, D3DX_FILTER_NONE, 0)
		== D3DERR_INVALIDCALL);
	CHECK((D3DX_FILTER_LINEAR & 0xff) == 3 && (D3DX_FILTER_POINT | D3DX_FILTER_MIRROR) == 0x00070002);
	if (g_failed)
		return 1;
	printf("d3dx ok\n");
	return 0;
}
