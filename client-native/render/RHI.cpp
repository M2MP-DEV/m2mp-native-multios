// SPDX-License-Identifier: MIT
// RHI.cpp - backend-neutral part of the RHI: names and the device factory.
#include "RHI.h"

#ifdef M2_RHI_D3D11
#include "D3D11/D3D11Device.h"
#endif
#ifdef M2_RHI_SDL3GPU
#include "SDL3GPU/SDLGPUDevice.h"
#endif
#ifdef M2_RHI_GLES3
#include "GLES3/GLES3Device.h"
#endif

namespace rhi
{
	const char* ToString(FeatureLevel level)
	{
		switch (level)
		{
		case FeatureLevel::Level_9_3: return "9_3";
		case FeatureLevel::Level_10_0: return "10_0";
		case FeatureLevel::Level_10_1: return "10_1";
		case FeatureLevel::Level_11_0: return "11_0";
		case FeatureLevel::Level_11_1: return "11_1";
		}
		return "?";
	}

	const char* ToString(Backend backend)
	{
		switch (backend)
		{
		case Backend::D3D11: return "D3D11";
		case Backend::SDL3GPU: return "SDL3 GPU";
		case Backend::WebGPU: return "WebGPU";
		case Backend::GLES3: return "GLES3";
		}
		return "?";
	}

	std::unique_ptr<Device> CreateDevice(const DeviceDesc& desc, std::string* error)
	{
#ifdef M2_RHI_D3D11
		if (desc.backend == Backend::D3D11)
			return d3d11::CreateD3D11Device(desc, error);
#endif
#ifdef M2_RHI_SDL3GPU
		if (desc.backend == Backend::SDL3GPU)
			return sdlgpu::CreateSDLGPUDevice(desc, error);
#endif
#ifdef M2_RHI_GLES3
		if (desc.backend == Backend::GLES3)
			return gles3::CreateGLES3Device(desc, error);
#endif
		if (error) *error = std::string("backend not built in: ") + ToString(desc.backend);
		return nullptr;
	}
}
