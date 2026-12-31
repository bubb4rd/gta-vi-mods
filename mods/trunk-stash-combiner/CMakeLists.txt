file(READ "package/vise.mod.json" manifest)
string(JSON mod_version GET "${manifest}" version)
project(TrunkStashCombiner VERSION "${mod_version}" LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/W4 /WX /permissive-)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -Werror)
endif()

add_library(trunk_combiner_core STATIC src/config.cpp src/combiner_core.cpp src/ipc_protocol.cpp)
target_include_directories(trunk_combiner_core PUBLIC include)
target_link_libraries(trunk_combiner_core PUBLIC vise::sdk_cpp gta6_mods::common)

add_library(trunk_combiner_inventory STATIC src/scarlett_inventory.cpp src/vehicle_trunk_scanner.cpp)
target_link_libraries(trunk_combiner_inventory PUBLIC trunk_combiner_core)

add_library(trunk_bag_combiner MODULE src/plugin.cpp)
target_link_libraries(trunk_bag_combiner PRIVATE trunk_combiner_inventory)
target_compile_definitions(trunk_bag_combiner PRIVATE TRUNK_VERSION="${PROJECT_VERSION}")
set_target_properties(trunk_bag_combiner PROPERTIES PREFIX "")
if(WIN32)
    set_target_properties(trunk_bag_combiner PROPERTIES SUFFIX ".asi")
endif()

if(BUILD_TESTING)
    add_executable(combiner_core_tests tests/combiner_core_tests.cpp)
    target_link_libraries(combiner_core_tests PRIVATE trunk_combiner_core)
    add_test(NAME combiner_core_tests COMMAND combiner_core_tests)

    add_executable(inventory_transfer_tests tests/inventory_transfer_tests.cpp)
    target_link_libraries(inventory_transfer_tests PRIVATE trunk_combiner_inventory)
    add_test(NAME inventory_transfer_tests COMMAND inventory_transfer_tests)

    if(WIN32)
        add_executable(plugin_abi_smoke_tests tests/plugin_abi_smoke_tests.cpp)
        target_link_libraries(plugin_abi_smoke_tests PRIVATE vise::sdk_cpp)
        add_dependencies(plugin_abi_smoke_tests trunk_bag_combiner)
        add_test(NAME plugin_abi_smoke_tests COMMAND plugin_abi_smoke_tests "$<TARGET_FILE:trunk_bag_combiner>")
    endif()
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "package/vise.mod.json")
set(stage "${CMAKE_CURRENT_BINARY_DIR}/release/$<CONFIG>")
set(pkg "${stage}/trunk_bag_combiner")
set(dist_dir "${CMAKE_BINARY_DIR}/dist")
add_custom_target(package_trunk_bag_combiner
    COMMAND ${CMAKE_COMMAND} -E make_directory "${pkg}/plugins" "${pkg}/scripts" "${dist_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:trunk_bag_combiner>" "${pkg}/plugins/"
    COMMAND ${CMAKE_COMMAND} -E copy package/vise.mod.json package/trunk_bag_combiner.defaults.ini
            "${CMAKE_SOURCE_DIR}/LICENSE" README.md "${pkg}/"
    COMMAND ${CMAKE_COMMAND} -E copy package/scripts/main.luau "${pkg}/scripts/"
    COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/third_party/vise/LICENSE" "${pkg}/LICENSE-VISE"
    COMMAND ${CMAKE_COMMAND} -E chdir "${stage}" ${CMAKE_COMMAND} -E tar cf
            "${dist_dir}/trunk_bag_combiner-${PROJECT_VERSION}.zip" --format=zip --
            trunk_bag_combiner/vise.mod.json trunk_bag_combiner/trunk_bag_combiner.defaults.ini
            trunk_bag_combiner/plugins/$<TARGET_FILE_NAME:trunk_bag_combiner>
            trunk_bag_combiner/scripts/main.luau trunk_bag_combiner/LICENSE
            trunk_bag_combiner/LICENSE-VISE trunk_bag_combiner/README.md
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS trunk_bag_combiner VERBATIM)
