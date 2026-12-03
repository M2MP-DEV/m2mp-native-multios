# SPDX-License-Identifier: MIT
# Client platform layer (window, events, clock, paths, settings, network, worker thread, crash log, protected
# secrets), the Windows compatibility headers for Linux and macOS and the render layer (RHI with the SDL3 GPU and GLES3
# backends and a Direct3D 9 bridge onto it). No header of an engine is used.
# Use from another project with add_subdirectory(); link m2native::platform and, outside Windows, m2native::wincompat;
# with M2N_RENDER also m2native::rhi and m2native::d3d9bridge.
#
# Inputs (set before add_subdirectory, or on the command line):
#   M2N_PLATFORM_SDL3       ON: SDL3 backend (default outside Windows), OFF: Win32 backend (default on Windows)
#   M2N_SDL3_TARGET         CMake target of SDL3 to link; empty: find_package(SDL3) is used (SDL3 backend)
#   M2N_STB_INCLUDE_DIR     folder with stb_image.h (SDL3 backend: window icon and cursors)
#   M2N_SODIUM_TARGET       CMake target of libsodium (protected secrets, outside Windows); empty: pkg-config
#                           "libsodium"; if neither is found, SecretStore.cpp is left out
#   M2N_WINCOMPAT_D3DX      ON: also build the two D3DX helpers (WinCompatD3DX.cpp, declared in wincompat/include/d3dx9.h),
#                           default ON
#   M2N_RENDER              ON: build the render layer (render/), default OFF
#   M2N_AUDIO               ON: build the sound engine (audio/, target m2native::audio), default OFF
#   M2N_TREES               ON: build SpeedTreeRT Lite (trees/, target m2native::speedtree_lite), default OFF;
#                           needs M2N_SPEEDTREE_INCLUDE_DIR, the folder of your own SpeedTreeRT.h (not shipped)
#   M2N_MINIAUDIO_DIR       folder of miniaudio 0.11.22 (miniaudio.h, stb_vorbis.c, extras/decoders/libopus)
#   M2N_XIPH_DIR            folder with libogg-1.3.5, opus-1.5.2 and opusfile-0.12
#   M2N_RENDER_SDL3GPU      ON: SDL3 GPU backend of the RHI (Metal, Vulkan, Direct3D 12), default ON with M2N_RENDER
#   M2N_RENDER_GLES3        ON: GLES3 backend of the RHI (OpenGL ES 3.0 through SDL3, WebGL2 under Emscripten),
#                           default OFF
#   M2N_CLIENT_BUILD_TESTS  ON: build and register the offline tests (default ON when this is the top project)
cmake_minimum_required(VERSION 3.20)

set(_m2n_top FALSE)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_m2n_top TRUE)
  project(m2native_client_native LANGUAGES C CXX)
  if(NOT CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
  endif()
endif()

if(WIN32)
  set(_m2n_sdl3_default OFF)
else()
  set(_m2n_sdl3_default ON)
endif()
option(M2N_PLATFORM_SDL3 "Platform layer on SDL3 instead of Win32" ${_m2n_sdl3_default})
set(M2N_SDL3_TARGET "" CACHE STRING "CMake target of SDL3 (empty: find_package(SDL3))")
set(M2N_STB_INCLUDE_DIR "" CACHE PATH "Folder with stb_image.h (SDL3 backend)")
set(M2N_SODIUM_TARGET "" CACHE STRING "CMake target of libsodium (empty: pkg-config libsodium)")
option(M2N_WINCOMPAT_D3DX "Build WinCompatD3DX.cpp (D3DXGetFVFVertexSize, D3DXLoadSurfaceFromSurface)" ON)
option(M2N_RENDER "Build the render layer (RHI, Direct3D 9 bridge)" OFF)
option(M2N_AUDIO "Build the sound engine" OFF)
option(M2N_TREES "Build SpeedTreeRT Lite (needs your own SpeedTreeRT.h)" OFF)
set(M2N_SPEEDTREE_INCLUDE_DIR "" CACHE PATH "Folder of SpeedTreeRT.h (SpeedTreeRT 1.x SDK)")
set(M2N_MINIAUDIO_DIR "" CACHE PATH "Folder of miniaudio (sound engine)")
set(M2N_XIPH_DIR "" CACHE PATH "Folder of libogg, opus and opusfile (sound engine)")
option(M2N_RENDER_SDL3GPU "SDL3 GPU backend of the RHI" ON)
option(M2N_RENDER_GLES3 "GLES3 backend of the RHI (OpenGL ES 3.0, WebGL2)" OFF)
option(M2N_CLIENT_BUILD_TESTS "Build the offline tests" ${_m2n_top})

set(_m2n_dir ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Threads REQUIRED)

# --- platform layer
set(_m2n_platform_src platform/src/Net.cpp platform/src/Settings.cpp platform/src/Toml.cpp platform/src/Worker.cpp)
if(M2N_PLATFORM_SDL3)
  list(APPEND _m2n_platform_src platform/src/sdl3/PlatformSDL3.cpp)
else()
  list(APPEND _m2n_platform_src platform/src/win32/PlatformWin32.cpp)
endif()

set(_m2n_sodium "${M2N_SODIUM_TARGET}")
if(NOT WIN32)
  list(APPEND _m2n_platform_src platform/src/posix/CrashHandlerPosix.cpp)
  if(NOT _m2n_sodium)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
      pkg_check_modules(M2N_SODIUM QUIET IMPORTED_TARGET libsodium)
      if(M2N_SODIUM_FOUND)
        set(_m2n_sodium PkgConfig::M2N_SODIUM)
      endif()
    endif()
  endif()
  if(_m2n_sodium)
    list(APPEND _m2n_platform_src platform/src/posix/SecretStore.cpp)
  else()
    message(STATUS "m2native platform: libsodium not found, no protected secret storage")
  endif()
endif()

add_library(m2native_platform STATIC ${_m2n_platform_src})
add_library(m2native::platform ALIAS m2native_platform)
target_include_directories(m2native_platform PUBLIC ${_m2n_dir}/platform/include)
target_link_libraries(m2native_platform PUBLIC Threads::Threads)
target_compile_features(m2native_platform PUBLIC cxx_std_17)
set_target_properties(m2native_platform PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(_m2n_sodium)
  target_link_libraries(m2native_platform PUBLIC ${_m2n_sodium})
endif()
if(WIN32)
  target_link_libraries(m2native_platform PUBLIC ws2_32)
endif()
if(APPLE)
  target_link_libraries(m2native_platform PUBLIC "-framework Security" "-framework CoreFoundation" "-framework IOKit")
endif()
set(_m2n_sdl3 "${M2N_SDL3_TARGET}")
if(NOT _m2n_sdl3 AND (M2N_PLATFORM_SDL3 OR (M2N_RENDER AND (M2N_RENDER_SDL3GPU OR M2N_RENDER_GLES3))))
  find_package(SDL3 3.2 CONFIG REQUIRED)
  set(_m2n_sdl3 SDL3::SDL3)
endif()
if(M2N_PLATFORM_SDL3)
  target_link_libraries(m2native_platform PUBLIC ${_m2n_sdl3})
  if(M2N_STB_INCLUDE_DIR)
    target_include_directories(m2native_platform PRIVATE ${M2N_STB_INCLUDE_DIR})
  endif()
endif()
if(NOT MSVC)
  target_compile_options(m2native_platform PRIVATE -Wall)
endif()

# --- Windows compatibility headers and the POSIX backend behind them (not on Windows)
if(NOT WIN32)
  set(_m2n_wincompat_src wincompat/src/WinCompat.cpp wincompat/src/WinCompatPlatform.cpp)
  if(M2N_WINCOMPAT_D3DX)
    list(APPEND _m2n_wincompat_src wincompat/src/WinCompatD3DX.cpp)
  endif()
  add_library(m2native_wincompat STATIC ${_m2n_wincompat_src})
  add_library(m2native::wincompat ALIAS m2native_wincompat)
  # the include folder shadows <windows.h> and friends: it goes to the code that needs them, nothing else
  target_include_directories(m2native_wincompat PUBLIC ${_m2n_dir}/wincompat/include)
  target_link_libraries(m2native_wincompat PUBLIC m2native_platform)
  if(APPLE)
    target_link_libraries(m2native_wincompat PUBLIC iconv)
  endif()
endif()

# --- render layer: backend-neutral RHI, the fixed-function translator, the backends and the Direct3D 9 bridge.
# The uber-shader is compiled into a shader pack by render/shaders/build_shaders.py; the pack is loaded at run time.
if(M2N_RENDER)
  add_library(m2native_rhi STATIC render/RHI.cpp render/ff/FFTranslator.cpp)
  add_library(m2native::rhi ALIAS m2native_rhi)
  target_include_directories(m2native_rhi PUBLIC ${_m2n_dir}/render)
  target_compile_features(m2native_rhi PUBLIC cxx_std_20)
  if(WIN32)
    target_sources(m2native_rhi PRIVATE render/D3D11/D3D11Device.cpp)
    target_link_libraries(m2native_rhi PUBLIC d3d11 dxgi)
    target_compile_definitions(m2native_rhi PUBLIC M2_RHI_D3D11 PRIVATE UNICODE _UNICODE)
  endif()
  if(M2N_RENDER_SDL3GPU)
    target_sources(m2native_rhi PRIVATE render/SDL3GPU/SDLGPUDevice.cpp)
    target_link_libraries(m2native_rhi PUBLIC ${_m2n_sdl3})
    target_compile_definitions(m2native_rhi PUBLIC M2_RHI_SDL3GPU)
    # Direct3D 9 calls of an existing client, translated onto the RHI (Windows: real d3d9.h, elsewhere wincompat)
    # D3D9Stubs.h is written at build time from the own wincompat/include/d3d9.h (tools/gen_d3d9_stubs.py)
    find_package(Python3 3.12 COMPONENTS Interpreter REQUIRED)
    set(_m2n_stubs ${CMAKE_CURRENT_BINARY_DIR}/m2native_generated/D3D9Stubs.h)
    add_custom_command(OUTPUT ${_m2n_stubs}
      COMMAND Python3::Interpreter ${_m2n_dir}/../tools/gen_d3d9_stubs.py ${_m2n_dir}/wincompat/include/d3d9.h ${_m2n_stubs}
      DEPENDS ${_m2n_dir}/../tools/gen_d3d9_stubs.py ${_m2n_dir}/wincompat/include/d3d9.h
      COMMENT "Writing D3D9Stubs.h" VERBATIM)
    add_library(m2native_d3d9bridge STATIC render/D3D9Bridge/D3D9Bridge.cpp ${_m2n_stubs})
    add_library(m2native::d3d9bridge ALIAS m2native_d3d9bridge)
    target_include_directories(m2native_d3d9bridge PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/m2native_generated)
    target_link_libraries(m2native_d3d9bridge PUBLIC m2native_rhi PRIVATE m2native_platform)
    if(NOT WIN32)
      target_link_libraries(m2native_d3d9bridge PRIVATE m2native_wincompat)
    endif()
  endif()
  if(M2N_RENDER_GLES3)
    target_sources(m2native_rhi PRIVATE render/GLES3/GLES3Device.cpp)
    target_link_libraries(m2native_rhi PUBLIC ${_m2n_sdl3})
    target_compile_definitions(m2native_rhi PUBLIC M2_RHI_GLES3)
  endif()
  if(MSVC)
    target_compile_options(m2native_rhi PRIVATE /W4 /permissive- /utf-8)
  endif()
endif()

# --- sound engine: miniaudio with stb_vorbis and Ogg Opus (libogg, libopus, libopusfile built from source)
if(M2N_AUDIO)
  if(NOT EXISTS "${M2N_MINIAUDIO_DIR}/miniaudio.h" OR NOT EXISTS "${M2N_XIPH_DIR}/opus-1.5.2/include/opus.h")
    message(FATAL_ERROR "M2N_AUDIO needs M2N_MINIAUDIO_DIR and M2N_XIPH_DIR (tools/fetch_deps.py)")
  endif()
  set(_x ${M2N_XIPH_DIR})
  # float build of opus: the files of celt_sources.mk, silk_sources.mk and opus_sources.mk
  file(STRINGS ${_m2n_dir}/audio/xiph/opus-sources.txt _m2n_opus_src)
  list(TRANSFORM _m2n_opus_src PREPEND ${_x}/opus-1.5.2/)
  set(_m2n_codec_src ${_m2n_opus_src}
    ${_x}/libogg-1.3.5/src/bitwise.c ${_x}/libogg-1.3.5/src/framing.c
    ${_x}/opusfile-0.12/src/info.c ${_x}/opusfile-0.12/src/internal.c
    ${_x}/opusfile-0.12/src/opusfile.c ${_x}/opusfile-0.12/src/stream.c)
  add_library(m2native_audio STATIC audio/AudioEngine.cpp audio/miniaudio_impl.c audio/codecs_opus.c ${_m2n_codec_src})
  add_library(m2native::audio ALIAS m2native_audio)
  # libogg's configure step writes ogg/config_types.h; the fixed-width types of <stdint.h> fit every target
  set(_m2n_ogg_cfg ${CMAKE_CURRENT_BINARY_DIR}/m2native_ogg)
  file(WRITE ${_m2n_ogg_cfg}/ogg/config_types.h "#ifndef __CONFIG_TYPES_H__\n#define __CONFIG_TYPES_H__\n#include <stdint.h>\n"
    "typedef int16_t ogg_int16_t;\ntypedef uint16_t ogg_uint16_t;\ntypedef int32_t ogg_int32_t;\n"
    "typedef uint32_t ogg_uint32_t;\ntypedef int64_t ogg_int64_t;\ntypedef uint64_t ogg_uint64_t;\n#endif\n")
  target_include_directories(m2native_audio PUBLIC ${_m2n_dir}/audio
    PRIVATE ${M2N_MINIAUDIO_DIR} ${_m2n_ogg_cfg} ${_x}/libogg-1.3.5/include ${_x}/opus-1.5.2/include ${_x}/opus-1.5.2
    ${_x}/opus-1.5.2/celt ${_x}/opus-1.5.2/silk ${_x}/opus-1.5.2/silk/float ${_x}/opusfile-0.12/include)
  target_compile_definitions(m2native_audio PRIVATE OPUS_BUILD HAVE_LRINTF HAVE_LRINT
    $<IF:$<C_COMPILER_ID:MSVC>,USE_ALLOCA,VAR_ARRAYS>)
  # third-party code keeps its own warnings quiet
  set_source_files_properties(${_m2n_codec_src} audio/miniaudio_impl.c audio/codecs_opus.c
    PROPERTIES COMPILE_OPTIONS $<IF:$<C_COMPILER_ID:MSVC>,/w,-w>)
  target_link_libraries(m2native_audio PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
  if(UNIX)
    target_link_libraries(m2native_audio PUBLIC m)   # miniaudio loads the system audio libraries at run time
  endif()
endif()

# --- trees: the SpeedTreeRT 1.6 interface on converted .m2tree files. The class declaration is the SDK's own
# SpeedTreeRT.h, which this project does not ship; without it the switch stays off and trees are not drawn.
if(M2N_TREES)
  if(NOT EXISTS "${M2N_SPEEDTREE_INCLUDE_DIR}/SpeedTreeRT.h")
    message(FATAL_ERROR "M2N_TREES needs M2N_SPEEDTREE_INCLUDE_DIR with SpeedTreeRT.h (docs/integrate-client.md)")
  endif()
  add_library(m2native_speedtree_lite STATIC trees/SpeedTreeRTLite.cpp)
  add_library(m2native::speedtree_lite ALIAS m2native_speedtree_lite)
  target_include_directories(m2native_speedtree_lite PUBLIC ${_m2n_dir}/trees PRIVATE ${M2N_SPEEDTREE_INCLUDE_DIR})
  target_compile_definitions(m2native_speedtree_lite PUBLIC M2_SPEEDTREE_LITE)
endif()

# --- offline tests
if(M2N_CLIENT_BUILD_TESTS AND NOT WIN32)
  enable_testing()
  add_executable(m2native_crashhandler_test platform/src/posix/CrashHandlerPosix.cpp tests/CrashHandlerPosixTest.cpp)
  target_include_directories(m2native_crashhandler_test PRIVATE ${_m2n_dir}/platform/include)
  add_test(NAME crashhandler COMMAND m2native_crashhandler_test)

  add_executable(m2native_wincompat_test wincompat/src/WinCompat.cpp tests/WinCompatTest.cpp)
  target_include_directories(m2native_wincompat_test PRIVATE ${_m2n_dir}/wincompat/include)
  if(APPLE)
    target_link_libraries(m2native_wincompat_test PRIVATE iconv)
  endif()
  add_test(NAME wincompat COMMAND m2native_wincompat_test)
  set_tests_properties(wincompat PROPERTIES PASS_REGULAR_EXPRESSION "wincompat ok")

  add_executable(m2native_wincompat_d3dx_test wincompat/src/WinCompatD3DX.cpp tests/WinCompatD3DXTest.cpp)
  target_include_directories(m2native_wincompat_d3dx_test PRIVATE ${_m2n_dir}/wincompat/include)
  add_test(NAME wincompat_d3dx COMMAND m2native_wincompat_d3dx_test)
  set_tests_properties(wincompat_d3dx PROPERTIES PASS_REGULAR_EXPRESSION "d3dx ok")
endif()
if(M2N_CLIENT_BUILD_TESTS AND M2N_RENDER)
  enable_testing()
  add_executable(m2native_ff_translator_test render/tests/ff_translator_test.cpp)
  target_link_libraries(m2native_ff_translator_test PRIVATE m2native_rhi)
  add_test(NAME ff_translator COMMAND m2native_ff_translator_test)
  if(M2N_RENDER_SDL3GPU OR M2N_RENDER_GLES3)
    # needs a GPU and a window: built, not registered as an offline test
    add_executable(m2native_rhi_sdl_test render/tests/rhi_sdl_test.cpp)
    target_link_libraries(m2native_rhi_sdl_test PRIVATE m2native_rhi)
  endif()
  if(WIN32)
    add_executable(m2native_rhi_smoke render/tests/rhi_smoke.cpp)
    target_link_libraries(m2native_rhi_smoke PRIVATE m2native_rhi)
  endif()
endif()
