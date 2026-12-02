# SPDX-License-Identifier: MIT
# m2tree_convert: .spt -> .m2tree with your own copy of the SpeedTreeRT 1.x SDK (Windows x64 only; not part of
# this project and never shipped with it).
#   cmake -S trees/tools -B <build> -DM2N_SPEEDTREE_DIR=<folder with SpeedTreeRT.h, SpeedTreeRT.lib, SpeedTreeRT.dll>
#   cmake --build <build> --config Release
cmake_minimum_required(VERSION 3.20)
project(m2tree_convert CXX)
if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "m2tree_convert needs Windows x64 (SpeedTreeRT.dll)")
endif()
set(M2N_SPEEDTREE_DIR "" CACHE PATH "Folder with SpeedTreeRT.h, SpeedTreeRT.lib and SpeedTreeRT.dll")
foreach(f SpeedTreeRT.h SpeedTreeRT.lib SpeedTreeRT.dll)
  if(NOT EXISTS "${M2N_SPEEDTREE_DIR}/${f}")
    message(FATAL_ERROR "M2N_SPEEDTREE_DIR has no ${f}")
  endif()
endforeach()
set(CMAKE_CXX_STANDARD 20)
add_executable(m2tree_convert m2tree_convert.cpp)
target_include_directories(m2tree_convert PRIVATE ${M2N_SPEEDTREE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(m2tree_convert PRIVATE ${M2N_SPEEDTREE_DIR}/SpeedTreeRT.lib)
target_compile_definitions(m2tree_convert PRIVATE _CRT_SECURE_NO_WARNINGS)
add_custom_command(TARGET m2tree_convert POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
  ${M2N_SPEEDTREE_DIR}/SpeedTreeRT.dll $<TARGET_FILE_DIR:m2tree_convert>)
