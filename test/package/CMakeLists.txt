cmake_minimum_required(VERSION 3.28)

project(MaaFrameworkPackageTest LANGUAGES C CXX)

set(control_unit_components MaaCustomControlUnit)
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

foreach(backend IN LISTS control_unit_components)
    add_executable(${backend}PackageTest ${backend}.cpp)
    target_link_libraries(${backend}PackageTest PRIVATE MaaFramework::${backend})
    add_test(NAME ${backend}PackageTest COMMAND ${backend}PackageTest)
endforeach()

foreach(plugin MaaTestControllerPlugin MaaTestIncompatibleControllerPlugin)
    add_library(${plugin} MODULE controller_plugin.cpp)
    target_link_libraries(${plugin} PRIVATE MaaFramework::MaaFramework)
    target_compile_definitions(${plugin} PRIVATE MAA_PLUGIN_EXPORTS)
    target_compile_features(${plugin} PRIVATE cxx_std_17)
endforeach()
target_compile_definitions(MaaTestIncompatibleControllerPlugin PRIVATE TEST_INCOMPATIBLE_ABI)
set_target_properties(MaaTestIncompatibleControllerPlugin PROPERTIES
    OUTPUT_NAME MaaTestControllerPlugin
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/incompatible"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/incompatible"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/incompatible")

add_library(MaaTestVersionOnlyPlugin MODULE version_only_plugin.c)
target_link_libraries(MaaTestVersionOnlyPlugin PRIVATE MaaFramework::MaaInterface)
target_compile_definitions(MaaTestVersionOnlyPlugin PRIVATE MAA_PLUGIN_EXPORTS)

add_executable(MaaControllerLibraryTest controller_library.cpp)
target_link_libraries(MaaControllerLibraryTest PRIVATE MaaFramework::MaaFramework)
target_compile_features(MaaControllerLibraryTest PRIVATE cxx_std_17)
add_test(NAME MaaControllerLibraryTest COMMAND MaaControllerLibraryTest
    $<TARGET_FILE:MaaTestControllerPlugin> $<TARGET_FILE:MaaTestIncompatibleControllerPlugin>
    $<TARGET_FILE:MaaFramework::MaaFramework> $<TARGET_FILE:MaaTestVersionOnlyPlugin>)
