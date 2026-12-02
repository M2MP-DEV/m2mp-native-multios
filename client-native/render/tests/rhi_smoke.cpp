// SPDX-License-Identifier: MIT
// rhi_smoke - creates a hidden window, a D3D11 device through the RHI, clears
// and presents 60 frames, prints feature level and adapter.
// Usage: rhi_smoke [--warp] [--max 10_0|9_3|...] [--show] [--hdr]
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>

#include "../RHI.h"

static rhi::FeatureLevel ParseLevel(const char* s)
{
	if (!strcmp(s, "9_3")) return rhi::FeatureLevel::Level_9_3;
	if (!strcmp(s, "10_0")) return rhi::FeatureLevel::Level_10_0;
	if (!strcmp(s, "10_1")) return rhi::FeatureLevel::Level_10_1;
	if (!strcmp(s, "11_0")) return rhi::FeatureLevel::Level_11_0;
	return rhi::FeatureLevel::Level_11_1;
}

int main(int argc, char** argv)
{
	rhi::DeviceDesc dd;
	bool show = false;
	rhi::HdrMode hdr = rhi::HdrMode::Off;
	for (int i = 1; i < argc; ++i)
	{
		if (!strcmp(argv[i], "--warp")) dd.software = true;
		else if (!strcmp(argv[i], "--show")) show = true;
		else if (!strcmp(argv[i], "--hdr")) hdr = rhi::HdrMode::Auto;
		else if (!strcmp(argv[i], "--max") && i + 1 < argc) dd.maxFeatureLevel = ParseLevel(argv[++i]);
	}

	WNDCLASSW wc{};
	wc.lpfnWndProc = DefWindowProcW;
	wc.hInstance = GetModuleHandleW(nullptr);
	wc.lpszClassName = L"rhi_smoke";
	RegisterClassW(&wc);
	HWND hwnd = CreateWindowW(wc.lpszClassName, L"rhi_smoke", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 640, 360, nullptr, nullptr, wc.hInstance, nullptr);
	if (!hwnd) { std::printf("FAIL: window\n"); return 1; }
	if (show) ShowWindow(hwnd, SW_SHOW);

	std::string err;
	auto device = rhi::CreateDevice(dd, &err);
	if (!device) { std::printf("FAIL: device: %s\n", err.c_str()); return 1; }
	const auto& caps = device->Caps();
	std::printf("backend=%s feature_level=%s software=%d adapter=\"%s\" vram=%llu MB profile=%d\n",
		rhi::ToString(device->GetBackend()), rhi::ToString(caps.featureLevel), int(caps.software), caps.adapterName.c_str(),
		(unsigned long long)(caps.dedicatedVideoMemory >> 20), int(rhi::DefaultProfile(caps.featureLevel)));

	rhi::SwapchainDesc sd;
	sd.nativeWindow = hwnd; sd.width = 640; sd.height = 360; sd.hdr = hdr;
	auto swap = device->CreateSwapchain(sd);
	if (!swap) { std::printf("FAIL: swapchain\n"); return 1; }
	const auto hi = swap->HdrInfo();
	std::printf("swapchain %ux%u format=%d colorspace=%d hdr_display=%d max_nits=%.0f\n", swap->Width(), swap->Height(),
		int(swap->BackBufferFormat()), int(swap->ActiveColorSpace()), int(hi.supported), hi.maxLuminance);

	int presented = 0;
	for (int frame = 0; frame < 60; ++frame)
	{
		MSG msg;
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
		auto& cmd = device->BeginFrame();
		rhi::RenderPassDesc pass;
		pass.color[0].clear = { 0.1f, 0.2f + frame / 120.0f, 0.4f, 1.0f };
		cmd.BeginRenderPass(pass);
		cmd.EndRenderPass();
		device->EndFrame();
		if (swap->Present()) ++presented;
	}
	std::printf("presented %d/60 frames\n", presented);
	swap.reset();
	device.reset();
	DestroyWindow(hwnd);
	std::printf(presented == 60 ? "OK\n" : "FAIL\n");
	return presented == 60 ? 0 : 1;
}
