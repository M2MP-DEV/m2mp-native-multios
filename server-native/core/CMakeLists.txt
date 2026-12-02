# SPDX-License-Identifier: MIT
# Source-independent server core: polling, semaphore, signals, MD5, small compat helpers.
# Use from another project with add_subdirectory(); link m2native::server_core.
cmake_minimum_required(VERSION 3.20)
project(m2native_server_core LANGUAGES C)

option(M2NATIVE_ENGINE_ALIASES
  "Also export the fdwatch_* and libmd-style MD5 function names (integration point ES1)" OFF)

set(_m2n_top FALSE)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_m2n_top TRUE)
endif()
option(M2NATIVE_BUILD_TESTS "Build m2native_selftest" ${_m2n_top})

find_package(Threads REQUIRED)

set(_m2n_src src/poll.c src/sync.c src/signal.c src/md5.c src/compat.c)
if(M2NATIVE_ENGINE_ALIASES)
  list(APPEND _m2n_src src/alias_fdwatch.c src/alias_md5.c)
endif()

add_library(m2native_server_core STATIC ${_m2n_src})
add_library(m2native::server_core ALIAS m2native_server_core)
target_include_directories(m2native_server_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(m2native_server_core PUBLIC Threads::Threads)
if(WIN32)
  target_link_libraries(m2native_server_core PUBLIC ws2_32)
endif()
set_target_properties(m2native_server_core PROPERTIES C_STANDARD 99 C_EXTENSIONS ON POSITION_INDEPENDENT_CODE ON)
if(NOT MSVC)
  target_compile_options(m2native_server_core PRIVATE -Wall -Wextra)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_compile_definitions(m2native_server_core PRIVATE _GNU_SOURCE)
endif()

if(M2NATIVE_BUILD_TESTS)
  enable_testing()
  add_executable(m2native_selftest test/selftest.c)
  target_link_libraries(m2native_selftest PRIVATE m2native_server_core)
  if(M2NATIVE_ENGINE_ALIASES)
    target_compile_definitions(m2native_selftest PRIVATE M2NATIVE_TEST_ALIASES)
  endif()
  set_target_properties(m2native_selftest PROPERTIES C_STANDARD 99 C_EXTENSIONS ON)
  add_test(NAME m2native_selftest COMMAND m2native_selftest)
endif()
