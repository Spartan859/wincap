cmake_minimum_required(VERSION 3.20)
project(wincap_native LANGUAGES CXX)

add_library(wincap_native SHARED wincap_native.cpp)
target_compile_features(wincap_native PRIVATE cxx_std_17)
target_compile_definitions(wincap_native PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(wincap_native PRIVATE d3d11 dxgi)

if(MSVC)
  target_compile_options(wincap_native PRIVATE /W4 /EHsc)
endif()
