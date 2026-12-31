file(READ "package/vise.mod.json" manifest)
string(JSON mod_version GET "${manifest}" version)
project(PhoneDnd VERSION "${mod_version}" LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/W4 /WX /permissive- /utf-8)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -Werror)
endif()

add_library(phone_dnd_core STATIC src/config.cpp src/icons.cpp)
target_include_directories(phone_dnd_core PUBLIC include)
target_link_libraries(phone_dnd_core PUBLIC vise::sdk_cpp gta6_mods::common)

add_library(phone_dnd MODULE src/plugin.cpp)
target_link_libraries(phone_dnd PRIVATE phone_dnd_core)
target_compile_definitions(phone_dnd PRIVATE PHONE_DND_VERSION="${PROJECT_VERSION}")
set_target_properties(phone_dnd PROPERTIES PREFIX "")
if(WIN32)
    set_target_properties(phone_dnd PROPERTIES SUFFIX ".asi")
endif()

if(BUILD_TESTING)
    add_executable(phone_dnd_core_tests tests/phone_dnd_core_tests.cpp)
    target_link_libraries(phone_dnd_core_tests PRIVATE phone_dnd_core)
    add_test(NAME phone_dnd_core_tests COMMAND phone_dnd_core_tests)

    if(WIN32)
        add_executable(phone_dnd_abi_smoke_tests tests/phone_dnd_abi_smoke_tests.cpp)
        target_link_libraries(phone_dnd_abi_smoke_tests PRIVATE phone_dnd_core vise::sdk_cpp)
        add_dependencies(phone_dnd_abi_smoke_tests phone_dnd)
        add_test(NAME phone_dnd_abi_smoke_tests COMMAND phone_dnd_abi_smoke_tests "$<TARGET_FILE:phone_dnd>")
    endif()
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "package/vise.mod.json")
set(stage "${CMAKE_CURRENT_BINARY_DIR}/release/$<CONFIG>")
set(pkg "${stage}/phone_dnd")
set(dist_dir "${CMAKE_BINARY_DIR}/dist")
add_custom_target(package_phone_dnd
    COMMAND ${CMAKE_COMMAND} -E make_directory "${pkg}/plugins" "${pkg}/include/phone_dnd" "${dist_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:phone_dnd>" "${pkg}/plugins/"
    COMMAND ${CMAKE_COMMAND} -E copy package/vise.mod.json package/phone_dnd.defaults.json
            "${CMAKE_SOURCE_DIR}/LICENSE" README.md "${pkg}/"
    COMMAND ${CMAKE_COMMAND} -E copy include/phone_dnd/api.h "${pkg}/include/phone_dnd/"
    COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/third_party/vise/LICENSE" "${pkg}/LICENSE-VISE"
    COMMAND ${CMAKE_COMMAND} -E chdir "${stage}" ${CMAKE_COMMAND} -E tar cf
            "${dist_dir}/phone_dnd-${PROJECT_VERSION}.zip" --format=zip --
            phone_dnd/vise.mod.json phone_dnd/phone_dnd.defaults.json
            phone_dnd/plugins/$<TARGET_FILE_NAME:phone_dnd>
            phone_dnd/include/phone_dnd/api.h
            phone_dnd/LICENSE phone_dnd/LICENSE-VISE phone_dnd/README.md
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS phone_dnd VERBATIM)
