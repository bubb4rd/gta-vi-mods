cmake_minimum_required(VERSION 3.24)
project(GtaVIMods LANGUAGES CXX)
include(CTest)

set(VISE_SDK_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/vise/include"
    CACHE PATH "Path to the VISE SDK headers")
add_library(vise_sdk INTERFACE)
add_library(vise::sdk_cpp ALIAS vise_sdk)
target_include_directories(vise_sdk INTERFACE "${VISE_SDK_INCLUDE_DIR}")
target_compile_features(vise_sdk INTERFACE cxx_std_20)

add_library(gta6_mods_common INTERFACE)
add_library(gta6_mods::common ALIAS gta6_mods_common)
target_include_directories(gta6_mods_common INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/common/include")
target_compile_features(gta6_mods_common INTERFACE cxx_std_20)

add_subdirectory(mods/trunk-stash-combiner)
add_subdirectory(mods/money-uncap)
add_subdirectory(mods/phone-dnd)

add_custom_target(package_all
    DEPENDS
        package_trunk_bag_combiner
        package_money_uncap
        package_phone_dnd)
