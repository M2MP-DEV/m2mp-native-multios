// SPDX-License-Identifier: MIT
// SDLGPUDevice.h - SDL3 GPU backend of the RHI.
// One backend for Metal (macOS/iOS, native, no MoltenVK), D3D12 and Vulkan.
//
// Mapping:
//   uniforms   SetUniforms(Object) -> slot 0 (FFTransforms, b0), Material -> slot 1
//              (FFState, b1), Frame -> slot 2; pushed to vertex and fragment stage.
//   textures   SetTexture/SetSampler(Material, n) -> fragment sampler slot n
//              (texture and sampler bound as a pair; unbound = 1x1 white).
//   uploads    recorded per pass and replayed in a copy pass before the render
//              pass; a resource that is updated after a draw in the same pass used
//              it splits the pass (end, copy, continue with LoadOp::Load).
//   shaders    uber-shader variants from the shader pack of the device's format
//              (tools/build/shaders/build_shaders.py), DeviceDesc::shaderPack is
//              the folder with ff_uber.<dxil|spirv|msl>.pack.
//   swapchain  SwapchainDesc::nativeWindow is an SDL_Window*.
#pragma once

#include "../RHI.h"

namespace rhi::sdlgpu
{
	std::unique_ptr<Device> CreateSDLGPUDevice(const DeviceDesc& desc, std::string* error);
}
