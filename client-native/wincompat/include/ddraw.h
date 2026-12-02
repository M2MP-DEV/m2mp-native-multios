// SPDX-License-Identifier: MIT
#pragma once
// Non-Windows build: only the DirectDraw structures that describe the DDS
// file header (EterImageLib/DXTCImage.cpp reads it). No DirectDraw interface.
// Layout as in the Windows SDK; lpSurface is a pointer like on Windows x64.
#include "WinCompat.h"

typedef struct _DDCOLORKEY { DWORD dwColorSpaceLowValue, dwColorSpaceHighValue; } DDCOLORKEY;
typedef struct _DDPIXELFORMAT {
	DWORD dwSize, dwFlags, dwFourCC;
	union { DWORD dwRGBBitCount, dwYUVBitCount, dwZBufferBitDepth, dwAlphaBitDepth, dwLuminanceBitCount, dwBumpBitCount, dwPrivateFormatBitCount; };
	union { DWORD dwRBitMask, dwYBitMask, dwStencilBitDepth, dwLuminanceBitMask, dwBumpDuBitMask, dwOperations; };
	union { DWORD dwGBitMask, dwUBitMask, dwZBitMask, dwBumpDvBitMask; struct { WORD wFlipMSTypes, wBltMSTypes; } MultiSampleCaps; };
	union { DWORD dwBBitMask, dwVBitMask, dwStencilBitMask, dwBumpLuminanceBitMask; };
	union { DWORD dwRGBAlphaBitMask, dwYUVAlphaBitMask, dwLuminanceAlphaBitMask, dwRGBZBitMask, dwYUVZBitMask; };
} DDPIXELFORMAT, *LPDDPIXELFORMAT;
typedef struct _DDSCAPS { DWORD dwCaps; } DDSCAPS;
typedef struct _DDSCAPS2 { DWORD dwCaps, dwCaps2, dwCaps3; union { DWORD dwCaps4, dwVolumeDepth; }; } DDSCAPS2;
typedef struct _DDSURFACEDESC {
	DWORD dwSize, dwFlags, dwHeight, dwWidth;
	union { LONG lPitch; DWORD dwLinearSize; };
	DWORD dwBackBufferCount;
	union { DWORD dwMipMapCount, dwZBufferBitDepth, dwRefreshRate; };
	DWORD dwAlphaBitDepth, dwReserved;
	LPVOID lpSurface;
	DDCOLORKEY ddckCKDestOverlay, ddckCKDestBlt, ddckCKSrcOverlay, ddckCKSrcBlt;
	DDPIXELFORMAT ddpfPixelFormat;
	DDSCAPS ddsCaps;
} DDSURFACEDESC, *LPDDSURFACEDESC;
typedef struct _DDSURFACEDESC2 {
	DWORD dwSize, dwFlags, dwHeight, dwWidth;
	union { LONG lPitch; DWORD dwLinearSize; };
	union { DWORD dwBackBufferCount, dwDepth; };
	union { DWORD dwMipMapCount, dwRefreshRate, dwSrcVBHandle; };
	DWORD dwAlphaBitDepth, dwReserved;
	LPVOID lpSurface;
	union { DDCOLORKEY ddckCKDestOverlay; DWORD dwEmptyFaceColor; };
	DDCOLORKEY ddckCKDestBlt, ddckCKSrcOverlay, ddckCKSrcBlt;
	union { DDPIXELFORMAT ddpfPixelFormat; DWORD dwFVF; };
	DDSCAPS2 ddsCaps;
	DWORD dwTextureStage;
} DDSURFACEDESC2, *LPDDSURFACEDESC2;

#define DDSD_CAPS            0x00000001l
#define DDSD_HEIGHT          0x00000002l
#define DDSD_WIDTH           0x00000004l
#define DDSD_PITCH           0x00000008l
#define DDSD_BACKBUFFERCOUNT 0x00000020l
#define DDSD_ZBUFFERBITDEPTH 0x00000040l
#define DDSD_ALPHABITDEPTH   0x00000080l
#define DDSD_LPSURFACE       0x00000800l
#define DDSD_PIXELFORMAT     0x00001000l
#define DDSD_MIPMAPCOUNT     0x00020000l
#define DDSD_REFRESHRATE     0x00040000l
#define DDSD_LINEARSIZE      0x00080000l
#define DDSD_TEXTURESTAGE    0x00100000l
#define DDSD_DEPTH           0x00800000l

#define DDPF_ALPHAPIXELS     0x00000001l
#define DDPF_ALPHA           0x00000002l
#define DDPF_FOURCC          0x00000004l
#define DDPF_RGB             0x00000040l
#define DDPF_ALPHAPREMULT    0x00008000l
#define DDPF_LUMINANCE       0x00020000l
#define DDPF_D3DFORMAT       0x00200000l

#define DDSCAPS_COMPLEX        0x00000008l
#define DDSCAPS_OFFSCREENPLAIN 0x00000040l
#define DDSCAPS_PRIMARYSURFACE 0x00000200l
#define DDSCAPS_SYSTEMMEMORY   0x00000800l
#define DDSCAPS_TEXTURE        0x00001000l
#define DDSCAPS_MIPMAP         0x00400000l
#define DDSCAPS2_CUBEMAP       0x00000200l
#define DDSCAPS2_VOLUME        0x00200000l

#ifndef MAKEFOURCC
#define MAKEFOURCC(c0, c1, c2, c3) \
	((DWORD)((c0) & 0xff) | ((DWORD)((c1) & 0xff) << 8) | ((DWORD)((c2) & 0xff) << 16) | ((DWORD)((c3) & 0xff) << 24))
#endif
