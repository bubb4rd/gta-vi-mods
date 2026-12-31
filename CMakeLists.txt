cmake_minimum_required(VERSION 3.24)
project(GtaVIMods LANGUAGES CXX)
include(CTest)

set(VISE_SDK_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/vise/include"
    CACHE PATH "Path to the VISE SDK headers")
add_library(vise_sdk INTERFACE)
add_library(vise::sdk_cpp ALIAS vise_sdk)
target_include_directories(vise_sdk INTERFACE "${VISE_SDK_INCLUDE_DIR}")
target_compile_features(vise_sdk INTERFACE cxx_std_20)

add_subdirectory(mods/trunk-stash-combiner)
