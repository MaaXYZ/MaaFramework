cmake_minimum_required(VERSION 3.28)

project(MaaFrameworkPackageTest LANGUAGES C CXX)

set(control_unit_components MaaCustomControlUnit MaaHarmonyOSControlUnit)
if(WIN32)
    list(APPEND control_unit_components MaaWin32ControlUnit)
endif()
find_package(MaaFramework CONFIG REQUIRED COMPONENTS ${control_unit_components})

enable_testing()

add_executable(MaaFrameworkPackageTest main.cpp)
target_compile_features(MaaFrameworkPackageTest PRIVATE cxx_std_20)
target_link_libraries(
    MaaFrameworkPackageTest
    PRIVATE MaaFramework::MaaFramework
            MaaFramework::MaaToolkit
            MaaFramework::MaaAgentClient
            MaaFramework::MaaUtils)

add_test(NAME MaaFrameworkPackageTest COMMAND MaaFrameworkPackageTest)

if(TARGET MaaFramework::MaaBrowserControlUnit)
    list(APPEND control_unit_components MaaBrowserControlUnit)
    add_executable(MaaBrowserApiTest browser_api.c)
    target_link_libraries(MaaBrowserApiTest PRIVATE MaaFramework::MaaFramework MaaFramework::MaaToolkit)
    add_test(NAME MaaBrowserApiTest COMMAND MaaBrowserApiTest)
endif()

foreach(backend IN LISTS control_unit_components)
    add_executable(${backend}PackageTest ${backend}.cpp)
    target_link_libraries(${backend}PackageTest PRIVATE MaaFramework::${backend})
    add_test(NAME ${backend}PackageTest COMMAND ${backend}PackageTest)
endforeach()

foreach(plugin MaaTestControllerPlugin MaaTestSecondControllerPlugin MaaTestIncompatibleControllerPlugin)
    add_library(${plugin} SHARED controller_plugin.cpp)
    target_link_libraries(${plugin} PRIVATE MaaFramework::MaaFramework)
    target_compile_definitions(${plugin} PRIVATE MAA_PLUGIN_EXPORTS)
    target_compile_features(${plugin} PRIVATE cxx_std_17)
endforeach()
target_compile_definitions(MaaTestIncompatibleControllerPlugin PRIVATE TEST_INCOMPATIBLE_ABI)
foreach(plugin MaaTestSecondControllerPlugin MaaTestIncompatibleControllerPlugin)
    set_target_properties(${plugin} PROPERTIES
        OUTPUT_NAME MaaTestControllerPlugin
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins/${plugin}"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins/${plugin}"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins/${plugin}")
endforeach()

set(incomplete_plugins MaaTestMissingFactoryPlugin MaaTestMissingReleasePlugin)
if(UNIX)
    list(APPEND incomplete_plugins MaaTestInheritedFactoryPlugin)
endif()
foreach(plugin IN LISTS incomplete_plugins)
    add_library(${plugin} MODULE incomplete_controller_plugin.c)
    target_link_libraries(${plugin} PRIVATE MaaFramework::MaaInterface)
    target_compile_definitions(${plugin} PRIVATE MAA_PLUGIN_EXPORTS)
    list(APPEND incomplete_fixtures $<TARGET_FILE:${plugin}>)
endforeach()
target_compile_definitions(MaaTestMissingReleasePlugin PRIVATE TEST_MISSING_RELEASE)
if(UNIX)
    target_compile_definitions(MaaTestInheritedFactoryPlugin PRIVATE TEST_INHERITED_FACTORY)
    target_link_libraries(MaaTestInheritedFactoryPlugin PRIVATE MaaTestControllerPlugin)
endif()

add_executable(MaaControllerLibraryTest controller_library.cpp)
target_link_libraries(MaaControllerLibraryTest PRIVATE MaaFramework::MaaFramework MaaFramework::MaaUtils ${CMAKE_DL_LIBS})
target_compile_features(MaaControllerLibraryTest PRIVATE cxx_std_20)
add_test(NAME MaaControllerLibraryTest COMMAND MaaControllerLibraryTest
    $<TARGET_FILE:MaaTestControllerPlugin> $<TARGET_FILE:MaaTestSecondControllerPlugin>
    $<TARGET_FILE:MaaTestIncompatibleControllerPlugin> $<TARGET_FILE:MaaFramework::MaaFramework> ${incomplete_fixtures})
