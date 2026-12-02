// SPDX-License-Identifier: MIT
// D3D9Bridge.h - Direct3D 9 interfaces on top of the RHI.
//
// The client keeps talking Direct3D 9: the bridge hands out an IDirect3D9Ex
// whose CreateDeviceEx returns an IDirect3DDevice9Ex that records into an
// rhi::CommandList. Fixed-function state goes through rhi::ff::FFTranslator
// and the uber-shader; textures and vertex/index buffers keep a CPU copy that
// Lock/LockRect write and the draw uploads. The real Direct3D 9 stays the
// comparison backend (CMake option M2_RENDER_SDLGPU off, or M2MP_RENDER=dx9).
//
// Not covered yet (counted, logged once): vertex/pixel shaders, cube and
// volume textures, partial clears, streams other than 0.
#pragma once

namespace m2d3d9
{
	// Log hook for the client (TraceError); messages are one line, no newline.
	void SetLog(void (*log)(const char* line));

	// Creates the bridge's IDirect3D9Ex. The GPU device itself is created by
	// CreateDevice/CreateDeviceEx on the focus window (an SDL window).
	// Environment: M2MP_GPU_API=d3d12|vulkan|metal, M2MP_SHADER_PACK=<folder>
	// (default "shaders", the folder of ff_uber.<format>.pack).
	HRESULT Create(IDirect3D9Ex** out);

	// m2mp: resolution scaling and sharpening of the 3D world:
	// renderScale 0.25..1 (share of the pixel size the world
	// is drawn in), sharpen 0..1 (CAS strength; 0 with scale 1 = off). Between
	// BeginWorld and EndWorld the back buffer is the scene target; EndWorld
	// scales it up with sharpening, the UI then draws at full resolution.
	// Needs the pack's post shader (key 16); without it the pass stays off.
	// dev: a device of this bridge, else nothing happens (real Direct3D 9).
	void SetWorldScaling(float renderScale, float sharpen);
	// Upscaling below scale 1: true the FSR-1-like EASU pass (pack key 17,
	// followed by CAS at full resolution), false bilinear inside the CAS pass.
	// A pack without key 17 falls back to bilinear.
	void SetWorldUpscaler(bool easu);
	void BeginWorld(IDirect3DDevice9* dev);
	void EndWorld(IDirect3DDevice9* dev);

	// m2mp: sun shadows. Two cascades
	// in one atlas (2 * size x size, R32F light-space depth). Between
	// BeginShadowCascade and EndShadowCascade every draw goes into cascade c
	// with the caster shader (depth, alpha test of stage 0); the client sets
	// VIEW/PROJECTION to the light's matrices. SetShadowReceiver hands over
	// the receiver constants of the frame (nullptr = no sun shadows);
	// SetShadowReceive marks the draws that receive them (terrain shadow
	// pass, map objects, characters). Needs pack keys 0x100+, 33..35 and 48.
	struct ShadowParams
	{
		float matrix[2][16];         // (world - origin) -> light clip space per cascade, D3D row vectors
		float origin[3]{};           // receivers are taken relative to this point (large world coordinates would cancel in float)
		float strength = 1.0f;       // 0..1, how much of the sun's light a shadow takes
		float filter = 1.0f;         // 0 bilinear, 1 four taps, 2 nine taps (cascade 1 at most 1)
		float unlitShare = 0.5f;     // sun share of draws without lighting
		float depthBias[2]{}, normalOffset[2]{};
		float toLight[3]{ 0.0f, 0.0f, 1.0f };
		float edgeBand = 0.05f;      // cross-fade at the cascade border (UV)
		float fadeStart = 1e9f;      // distance from the eye where the shadows start to fade out
		float fadeEnd = 2e9f;        // and where they are gone
	};
	bool ShadowsAvailable(IDirect3DDevice9* dev);
	bool BeginShadowCascade(IDirect3DDevice9* dev, int cascade, unsigned size);
	void EndShadowCascade(IDirect3DDevice9* dev);
	void SetShadowReceiver(IDirect3DDevice9* dev, const ShadowParams* params);
	void SetShadowReceive(IDirect3DDevice9* dev, bool on);

	// m2mp: GPU time of a frame (development measurement): with the
	// environment variable M2MP_GPU_TIMING set, each frame waits for the GPU
	// and the time from submitting to completion is averaged (ms, over the
	// frames since the last call); -1 without measurement.
	float GpuFrameMs(IDirect3DDevice9* dev);
}
