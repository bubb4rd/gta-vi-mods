file(READ "package/vise.mod.json" manifest)
string(JSON mod_version GET "${manifest}" version)
project(MoneyUncap VERSION "${mod_version}" LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/W4 /WX /permissive- /utf-8)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -Werror)
endif()

add_library(money_uncap_core STATIC src/config.cpp)
target_include_directories(money_uncap_core PUBLIC include)
target_link_libraries(money_uncap_core PUBLIC vise::sdk_cpp gta6_mods::common)

add_library(money_uncap MODULE src/plugin.cpp)
target_link_libraries(money_uncap PRIVATE money_uncap_core)
target_compile_definitions(money_uncap PRIVATE MONEY_UNCAP_VERSION="${PROJECT_VERSION}")
set_target_properties(money_uncap PROPERTIES PREFIX "")
if(WIN32)
    set_target_properties(money_uncap PROPERTIES SUFFIX ".asi")
endif()

if(BUILD_TESTING)
    add_executable(money_uncap_core_tests tests/money_uncap_core_tests.cpp)
    target_link_libraries(money_uncap_core_tests PRIVATE money_uncap_core)
    add_test(NAME money_uncap_core_tests COMMAND money_uncap_core_tests)

    if(WIN32)
        add_executable(money_uncap_abi_smoke_tests tests/money_uncap_abi_smoke_tests.cpp)
        target_link_libraries(money_uncap_abi_smoke_tests PRIVATE money_uncap_core vise::sdk_cpp)
        add_dependencies(money_uncap_abi_smoke_tests money_uncap)
        add_test(NAME money_uncap_abi_smoke_tests COMMAND money_uncap_abi_smoke_tests "$<TARGET_FILE:money_uncap>")
    endif()
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "package/vise.mod.json")
set(stage "${CMAKE_CURRENT_BINARY_DIR}/release/$<CONFIG>")
set(pkg "${stage}/money_uncap")
set(dist_dir "${CMAKE_BINARY_DIR}/dist")
add_custom_target(package_money_uncap
    COMMAND ${CMAKE_COMMAND} -E make_directory "${pkg}/plugins" "${pkg}/include/money_uncap" "${dist_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:money_uncap>" "${pkg}/plugins/"
    COMMAND ${CMAKE_COMMAND} -E copy package/vise.mod.json package/money_uncap.defaults.json
            "${CMAKE_SOURCE_DIR}/LICENSE" README.md "${pkg}/"
    COMMAND ${CMAKE_COMMAND} -E copy include/money_uncap/api.h "${pkg}/include/money_uncap/"
    COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/third_party/vise/LICENSE" "${pkg}/LICENSE-VISE"
    COMMAND ${CMAKE_COMMAND} -E chdir "${stage}" ${CMAKE_COMMAND} -E tar cf
            "${dist_dir}/money_uncap-${PROJECT_VERSION}.zip" --format=zip --
            money_uncap/vise.mod.json money_uncap/money_uncap.defaults.json
            money_uncap/plugins/$<TARGET_FILE_NAME:money_uncap>
            money_uncap/include/money_uncap/api.h
            money_uncap/LICENSE money_uncap/LICENSE-VISE money_uncap/README.md
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS money_uncap VERBATIM)
