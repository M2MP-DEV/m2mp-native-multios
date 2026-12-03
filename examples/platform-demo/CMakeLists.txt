# SPDX-License-Identifier: MIT
# platform-demo: builds the client platform layer from client-native/ the way an application uses it
# (add_subdirectory, link m2native::platform) and one small program on top of it.
#
#   cmake -S examples/platform-demo -B build/platform-demo -DCMAKE_PREFIX_PATH=<SDL3 install> -DM2N_STB_INCLUDE_DIR=<deps>/stb
#   cmake --build build/platform-demo
#   ctest --test-dir build/platform-demo        (self test with a local echo server, Python 3.12 or later)
cmake_minimum_required(VERSION 3.25)
project(m2native_platform_demo CXX C)

set(M2N_CLIENT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../client-native ${CMAKE_CURRENT_BINARY_DIR}/client-native)

add_executable(platform-demo main.cpp)
target_link_libraries(platform-demo PRIVATE m2native::platform)
target_compile_features(platform-demo PRIVATE cxx_std_17)

enable_testing()
find_package(Python3 3.12 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME platform_demo COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/selftest.py $<TARGET_FILE:platform-demo>)
  set_tests_properties(platform_demo PROPERTIES PASS_REGULAR_EXPRESSION "platform-demo ok" TIMEOUT 60)
endif()
