// SPDX-License-Identifier: MIT
// D3D11Device.h - D3D11 backend of the RHI. Windows only.
#pragma once

#include "../RHI.h"

namespace rhi::d3d11
{
	// Creates a D3D11 device with the fallback list 11_1, 11_0, 10_1, 10_0, 9_3
	// (clamped to desc.min/maxFeatureLevel), hardware first, WARP if desc.software
	// or if no hardware device can be created.
	std::unique_ptr<Device> CreateD3D11Device(const DeviceDesc& desc, std::string* error);
}
