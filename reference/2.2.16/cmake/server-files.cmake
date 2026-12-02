# SPDX-License-Identifier: MIT
# ES1: source file list of the 2.2.16 reference server, with the replacements of the m2native core.
#
#   include(<m2native>/reference/2.2.16/cmake/server-files.cmake)
#   m2ref_server_files(<prepared tree>/server)        # sets M2REF_THECORE_SRC, M2REF_SQL_SRC
#   add_library(m2_thecore STATIC ${M2REF_THECORE_SRC})
#   m2ref_use_core(m2_thecore <m2native>/server-native/core)
#
# The file lists name files of libthecore and libsql only; the game and db executables take their sources by glob
# in your own CMake file. Compiler flags, dependencies and the remaining targets stay yours.

# Files of libthecore that the core replaces: fdwatch.c and xmd5.c leave the list, signal.c stays (guarded by ES3).
set(M2REF_THECORE_NAMES socket buffer log utils kstbl hangul heart main tea des gost memcpy DES_table signal)
set(M2REF_THECORE_REPLACED fdwatch xmd5)

function(m2ref_server_files server_dir)
  set(src "")
  foreach(n IN LISTS M2REF_THECORE_NAMES)
    list(APPEND src "${server_dir}/libthecore/src/${n}.c")
  endforeach()
  file(GLOB sql "${server_dir}/libsql/*.cpp")
  set(M2REF_THECORE_SRC "${src}" PARENT_SCOPE)
  set(M2REF_SQL_SRC "${sql}" PARENT_SCOPE)
  # the engine's C files are compiled as C++
  set_source_files_properties(${src} PROPERTIES LANGUAGE CXX)
endfunction()

# Adds the core (with the fdwatch and MD5 function names), the signal glue and the compile definition of ES3.
function(m2ref_use_core target core_dir)
  set(M2NATIVE_ENGINE_ALIASES ON CACHE BOOL "" FORCE)
  set(M2NATIVE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  if(NOT TARGET m2native::server_core)
    add_subdirectory("${core_dir}" "${CMAKE_BINARY_DIR}/m2native_core")
  endif()
  set(glue "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../glue/signal_glue.c")
  target_sources(${target} PRIVATE "${glue}")
  set_source_files_properties("${glue}" PROPERTIES LANGUAGE CXX)
  target_compile_definitions(${target} PUBLIC M2NATIVE_CORE=1)
  target_link_libraries(${target} PUBLIC m2native::server_core)
endfunction()
