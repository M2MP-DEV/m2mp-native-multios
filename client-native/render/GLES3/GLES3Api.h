// SPDX-License-Identifier: MIT
// GLES3Api.h - the OpenGL ES 3.0 entry points the GLES3 backend uses.
//
// Emscripten: the functions of <GLES3/gl3.h> are called directly (WebGL2).
// Elsewhere (ANGLE, desktop GLES drivers): the same names are function pointers,
// loaded once through SDL_GL_GetProcAddress by gl::Load(). The constants and types
// below are the values of the Khronos registry for OpenGL ES 3.0.
#pragma once

#include <cstddef>
#include <cstdint>

#if defined(__EMSCRIPTEN__)
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#else

#if defined(_WIN32) && !defined(_WIN64)
#define M2_GLAPI __stdcall
#else
#define M2_GLAPI
#endif

using GLenum = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
using GLboolean = unsigned char;
using GLfloat = float;
using GLbitfield = unsigned int;
using GLchar = char;
using GLubyte = unsigned char;
using GLintptr = std::intptr_t;
using GLsizeiptr = std::intptr_t;

#define GL_FALSE 0
#define GL_TRUE 1
#define GL_NONE 0
#define GL_ZERO 0
#define GL_ONE 1
#define GL_NO_ERROR 0
#define GL_INVALID_INDEX 0xFFFFFFFFu

#define GL_DEPTH_BUFFER_BIT 0x00000100
#define GL_STENCIL_BUFFER_BIT 0x00000400
#define GL_COLOR_BUFFER_BIT 0x00004000

#define GL_POINTS 0x0000
#define GL_LINES 0x0001
#define GL_LINE_STRIP 0x0003
#define GL_TRIANGLES 0x0004
#define GL_TRIANGLE_STRIP 0x0005

#define GL_SRC_COLOR 0x0300
#define GL_ONE_MINUS_SRC_COLOR 0x0301
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_DST_ALPHA 0x0304
#define GL_ONE_MINUS_DST_ALPHA 0x0305
#define GL_DST_COLOR 0x0306
#define GL_ONE_MINUS_DST_COLOR 0x0307
#define GL_CONSTANT_COLOR 0x8001
#define GL_ONE_MINUS_CONSTANT_COLOR 0x8002
#define GL_FUNC_ADD 0x8006
#define GL_MIN 0x8007
#define GL_MAX 0x8008
#define GL_FUNC_SUBTRACT 0x800A
#define GL_FUNC_REVERSE_SUBTRACT 0x800B

#define GL_NEVER 0x0200
#define GL_LESS 0x0201
#define GL_EQUAL 0x0202
#define GL_LEQUAL 0x0203
#define GL_GREATER 0x0204
#define GL_NOTEQUAL 0x0205
#define GL_GEQUAL 0x0206
#define GL_ALWAYS 0x0207

#define GL_KEEP 0x1E00
#define GL_REPLACE 0x1E01
#define GL_INCR 0x1E02
#define GL_DECR 0x1E03
#define GL_INVERT 0x150A
#define GL_INCR_WRAP 0x8507
#define GL_DECR_WRAP 0x8508

#define GL_FRONT 0x0404
#define GL_BACK 0x0405
#define GL_CW 0x0900
#define GL_CCW 0x0901

#define GL_CULL_FACE 0x0B44
#define GL_DEPTH_TEST 0x0B71
#define GL_STENCIL_TEST 0x0B90
#define GL_BLEND 0x0BE2
#define GL_SCISSOR_TEST 0x0C11
#define GL_POLYGON_OFFSET_FILL 0x8037

#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE_CUBE_MAP 0x8513
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X 0x8515
#define GL_TEXTURE_2D_ARRAY 0x8C1A
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_TEXTURE_WRAP_R 0x8072
#define GL_TEXTURE_MIN_LOD 0x813A
#define GL_TEXTURE_MAX_LOD 0x813B
#define GL_TEXTURE_MAX_LEVEL 0x813D
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_NEAREST_MIPMAP_NEAREST 0x2700
#define GL_LINEAR_MIPMAP_NEAREST 0x2701
#define GL_NEAREST_MIPMAP_LINEAR 0x2702
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_MIRRORED_REPEAT 0x8370

#define GL_BYTE 0x1400
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNSIGNED_SHORT 0x1403
#define GL_UNSIGNED_INT 0x1405
#define GL_FLOAT 0x1406
#define GL_HALF_FLOAT 0x140B
#define GL_UNSIGNED_SHORT_4_4_4_4 0x8033
#define GL_UNSIGNED_SHORT_5_5_5_1 0x8034
#define GL_UNSIGNED_SHORT_5_6_5 0x8363
#define GL_UNSIGNED_INT_2_10_10_10_REV 0x8368
#define GL_UNSIGNED_INT_24_8 0x84FA

#define GL_DEPTH_COMPONENT 0x1902
#define GL_RED 0x1903
#define GL_RGB 0x1907
#define GL_RGBA 0x1908
#define GL_DEPTH_STENCIL 0x84F9
#define GL_RGBA4 0x8056
#define GL_RGB5_A1 0x8057
#define GL_RGBA8 0x8058
#define GL_RGB10_A2 0x8059
#define GL_DEPTH_COMPONENT16 0x81A5
#define GL_R8 0x8229
#define GL_R16F 0x822D
#define GL_R32F 0x822E
#define GL_RGBA16F 0x881A
#define GL_DEPTH24_STENCIL8 0x88F0
#define GL_SRGB8_ALPHA8 0x8C43
#define GL_DEPTH_COMPONENT32F 0x8CAC
#define GL_RGB565 0x8D62

#define GL_ARRAY_BUFFER 0x8892
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#define GL_UNIFORM_BUFFER 0x8A11
#define GL_STREAM_DRAW 0x88E0
#define GL_STATIC_DRAW 0x88E4
#define GL_DYNAMIC_DRAW 0x88E8

#define GL_FRAMEBUFFER 0x8D40
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_RENDERBUFFER 0x8D41
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_STENCIL_ATTACHMENT 0x8D20
#define GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_COLOR 0x1800
#define GL_DEPTH 0x1801
#define GL_STENCIL 0x1802

#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_INFO_LOG_LENGTH 0x8B84

#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_EXTENSIONS 0x1F03
#define GL_NUM_EXTENSIONS 0x821D
#define GL_MAX_TEXTURE_SIZE 0x0D33
#define GL_MAX_SAMPLES 0x8D57
#define GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT 0x8A34
#define GL_UNPACK_ROW_LENGTH 0x0CF2
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ALIGNMENT 0x0D05

#endif // !__EMSCRIPTEN__

// Extensions (same values everywhere; Emscripten's headers may define them already).
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT3_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif

// X(return type, name without "gl", parameter list)
#define M2_GLES3_FUNCTIONS(X) \
	X(GLenum, GetError, (void)) \
	X(const GLubyte*, GetString, (GLenum name)) \
	X(const GLubyte*, GetStringi, (GLenum name, GLuint index)) \
	X(void, GetIntegerv, (GLenum pname, GLint* data)) \
	X(void, GetFloatv, (GLenum pname, GLfloat* data)) \
	X(void, Enable, (GLenum cap)) \
	X(void, Disable, (GLenum cap)) \
	X(void, Viewport, (GLint x, GLint y, GLsizei w, GLsizei h)) \
	X(void, DepthRangef, (GLfloat n, GLfloat f)) \
	X(void, Scissor, (GLint x, GLint y, GLsizei w, GLsizei h)) \
	X(void, BlendFuncSeparate, (GLenum sc, GLenum dc, GLenum sa, GLenum da)) \
	X(void, BlendEquationSeparate, (GLenum c, GLenum a)) \
	X(void, BlendColor, (GLfloat r, GLfloat g, GLfloat b, GLfloat a)) \
	X(void, ColorMask, (GLboolean r, GLboolean g, GLboolean b, GLboolean a)) \
	X(void, DepthFunc, (GLenum func)) \
	X(void, DepthMask, (GLboolean flag)) \
	X(void, StencilFunc, (GLenum func, GLint ref, GLuint mask)) \
	X(void, StencilOp, (GLenum sfail, GLenum dpfail, GLenum dppass)) \
	X(void, StencilMask, (GLuint mask)) \
	X(void, CullFace, (GLenum mode)) \
	X(void, FrontFace, (GLenum mode)) \
	X(void, PolygonOffset, (GLfloat factor, GLfloat units)) \
	X(void, ClearBufferfv, (GLenum buffer, GLint drawbuffer, const GLfloat* value)) \
	X(void, ClearBufferfi, (GLenum buffer, GLint drawbuffer, GLfloat depth, GLint stencil)) \
	X(void, GenBuffers, (GLsizei n, GLuint* buffers)) \
	X(void, DeleteBuffers, (GLsizei n, const GLuint* buffers)) \
	X(void, BindBuffer, (GLenum target, GLuint buffer)) \
	X(void, BufferData, (GLenum target, GLsizeiptr size, const void* data, GLenum usage)) \
	X(void, BufferSubData, (GLenum target, GLintptr offset, GLsizeiptr size, const void* data)) \
	X(void, BindBufferRange, (GLenum target, GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size)) \
	X(void, GenTextures, (GLsizei n, GLuint* textures)) \
	X(void, DeleteTextures, (GLsizei n, const GLuint* textures)) \
	X(void, BindTexture, (GLenum target, GLuint texture)) \
	X(void, ActiveTexture, (GLenum texture)) \
	X(void, TexStorage2D, (GLenum target, GLsizei levels, GLenum internalformat, GLsizei w, GLsizei h)) \
	X(void, TexStorage3D, (GLenum target, GLsizei levels, GLenum internalformat, GLsizei w, GLsizei h, GLsizei d)) \
	X(void, TexSubImage2D, (GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void* pixels)) \
	X(void, TexSubImage3D, (GLenum target, GLint level, GLint x, GLint y, GLint z, GLsizei w, GLsizei h, GLsizei d, GLenum format, GLenum type, const void* pixels)) \
	X(void, CompressedTexSubImage2D, (GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLsizei size, const void* data)) \
	X(void, CompressedTexSubImage3D, (GLenum target, GLint level, GLint x, GLint y, GLint z, GLsizei w, GLsizei h, GLsizei d, GLenum format, GLsizei size, const void* data)) \
	X(void, TexParameteri, (GLenum target, GLenum pname, GLint param)) \
	X(void, PixelStorei, (GLenum pname, GLint param)) \
	X(void, GenSamplers, (GLsizei n, GLuint* samplers)) \
	X(void, DeleteSamplers, (GLsizei n, const GLuint* samplers)) \
	X(void, BindSampler, (GLuint unit, GLuint sampler)) \
	X(void, SamplerParameteri, (GLuint sampler, GLenum pname, GLint param)) \
	X(void, SamplerParameterf, (GLuint sampler, GLenum pname, GLfloat param)) \
	X(GLuint, CreateShader, (GLenum type)) \
	X(void, ShaderSource, (GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length)) \
	X(void, CompileShader, (GLuint shader)) \
	X(void, GetShaderiv, (GLuint shader, GLenum pname, GLint* params)) \
	X(void, GetShaderInfoLog, (GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog)) \
	X(void, DeleteShader, (GLuint shader)) \
	X(GLuint, CreateProgram, (void)) \
	X(void, AttachShader, (GLuint program, GLuint shader)) \
	X(void, LinkProgram, (GLuint program)) \
	X(void, GetProgramiv, (GLuint program, GLenum pname, GLint* params)) \
	X(void, GetProgramInfoLog, (GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog)) \
	X(void, DeleteProgram, (GLuint program)) \
	X(void, UseProgram, (GLuint program)) \
	X(GLuint, GetUniformBlockIndex, (GLuint program, const GLchar* name)) \
	X(void, UniformBlockBinding, (GLuint program, GLuint index, GLuint binding)) \
	X(GLint, GetUniformLocation, (GLuint program, const GLchar* name)) \
	X(void, Uniform1i, (GLint location, GLint v0)) \
	X(void, GenVertexArrays, (GLsizei n, GLuint* arrays)) \
	X(void, DeleteVertexArrays, (GLsizei n, const GLuint* arrays)) \
	X(void, BindVertexArray, (GLuint array)) \
	X(void, EnableVertexAttribArray, (GLuint index)) \
	X(void, DisableVertexAttribArray, (GLuint index)) \
	X(void, VertexAttribPointer, (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer)) \
	X(void, DrawArrays, (GLenum mode, GLint first, GLsizei count)) \
	X(void, DrawArraysInstanced, (GLenum mode, GLint first, GLsizei count, GLsizei instancecount)) \
	X(void, DrawElements, (GLenum mode, GLsizei count, GLenum type, const void* indices)) \
	X(void, DrawElementsInstanced, (GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instancecount)) \
	X(void, GenFramebuffers, (GLsizei n, GLuint* framebuffers)) \
	X(void, DeleteFramebuffers, (GLsizei n, const GLuint* framebuffers)) \
	X(void, BindFramebuffer, (GLenum target, GLuint framebuffer)) \
	X(void, FramebufferTexture2D, (GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level)) \
	X(void, FramebufferTextureLayer, (GLenum target, GLenum attachment, GLuint texture, GLint level, GLint layer)) \
	X(void, FramebufferRenderbuffer, (GLenum target, GLenum attachment, GLenum rbtarget, GLuint renderbuffer)) \
	X(GLenum, CheckFramebufferStatus, (GLenum target)) \
	X(void, DrawBuffers, (GLsizei n, const GLenum* bufs)) \
	X(void, BlitFramebuffer, (GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter)) \
	X(void, InvalidateFramebuffer, (GLenum target, GLsizei n, const GLenum* attachments)) \
	X(void, GenRenderbuffers, (GLsizei n, GLuint* renderbuffers)) \
	X(void, DeleteRenderbuffers, (GLsizei n, const GLuint* renderbuffers)) \
	X(void, BindRenderbuffer, (GLenum target, GLuint renderbuffer)) \
	X(void, RenderbufferStorageMultisample, (GLenum target, GLsizei samples, GLenum internalformat, GLsizei w, GLsizei h)) \
	X(void, ReadPixels, (GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void* pixels)) \
	X(void, Finish, (void))

namespace rhi::gles3::gl
{
#if defined(__EMSCRIPTEN__)
	// direct calls into the WebGL2 bindings
#define M2_GL_WRAP(ret, name, params) template <class... A> inline ret name(A... a) { return ::gl##name(a...); }
	M2_GLES3_FUNCTIONS(M2_GL_WRAP)
#undef M2_GL_WRAP
	inline bool Load(void* (*)(const char*), const char** missing) { (void)missing; return true; }
#else
#define M2_GL_DECL(ret, name, params) using PFN_##name = ret (M2_GLAPI*) params; inline PFN_##name name = nullptr;
	M2_GLES3_FUNCTIONS(M2_GL_DECL)
#undef M2_GL_DECL
	// Resolves every entry point; on failure *missing names the first one not found.
	inline bool Load(void* (*getProc)(const char*), const char** missing)
	{
#define M2_GL_LOAD(ret, name, params) \
		name = reinterpret_cast<PFN_##name>(getProc("gl" #name)); \
		if (!name) { if (missing) *missing = "gl" #name; return false; }
		M2_GLES3_FUNCTIONS(M2_GL_LOAD)
#undef M2_GL_LOAD
		return true;
	}
#endif
}
