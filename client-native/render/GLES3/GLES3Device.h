// SPDX-License-Identifier: MIT
// GLES3Device.h - OpenGL ES 3.0 backend of the RHI. In the browser (Emscripten) this is WebGL2;
// the same backend serves ANGLE and Android devices without Vulkan.
//
// Mapping:
//   context    SDL3 creates an OpenGL ES 3.0 context on DeviceDesc::window (an SDL_Window*
//              created with SDL_WINDOW_OPENGL); without one the device opens a hidden 1x1 window.
//              CreateSwapchain makes the context current on the swapchain window.
//   orientation  the vertex shaders negate y (SPIRV-Cross --flip-vert-y), so row 0 of every
//              render target is the top row, as in Direct3D: uploads, viewports, scissors and
//              readback use Direct3D coordinates unchanged. The back buffer is a texture that
//              EndFrame copies upside down into the window; the winding flips with y, so the
//              front face is inverted. Depth goes from 0..1 to -1..1 (--fixup-clipspace).
//   uniforms   SetUniforms(Object) -> binding 0 (FFTransforms), Material -> 1 (FFState),
//              Frame -> 2 (FFShadow). Uniform buffers live on the CPU and are copied into a
//              streaming uniform buffer when a draw needs a new range.
//   textures   SetTexture/SetSampler(Material, n) -> texture unit n, sampler g_ts<n> in GLSL;
//              unbound = 1x1 white. BGRA and the 16-bit Direct3D formats are converted on upload.
//              BC1/2/3 use S3TC when the driver has it, otherwise they are decoded to RGBA8
//              (the SDL hint M2MP_GLES3_DECODE_BC=1 forces the decoder, for tests).
//   shaders    uber-shader variants from ff_uber.glsl.pack (build_shaders.py --formats glsl):
//              GLSL ES 3.00 from the SPIR-V through SPIRV-Cross; varyings are named v<location>.
//   multisample  render targets with sampleCount > 1 are renderbuffers; the pass end resolves
//              them into resolveTarget with a blit.
#pragma once

#include "../RHI.h"

namespace rhi::gles3
{
	std::unique_ptr<Device> CreateGLES3Device(const DeviceDesc& desc, std::string* error);
}
