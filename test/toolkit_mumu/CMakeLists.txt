cmake_minimum_required(VERSION 3.16)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(MaaToolkitMuMuAdbTests LANGUAGES CXX)
    enable_testing()
endif()

if(NOT WIN32)
    message(FATAL_ERROR "MuMu ADB discovery regression tests require Windows")
endif()

set(MAAUTILS_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../source/MaaUtils" CACHE PATH "MaaUtils source directory")
add_executable(MaaToolkitMuMuAdbTest mumu_adb_test.cpp)
target_compile_features(MaaToolkitMuMuAdbTest PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(MaaToolkitMuMuAdbTest PRIVATE /utf-8)
endif()
target_include_directories(MaaToolkitMuMuAdbTest PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../source/MaaToolkit"
    "${MAAUTILS_SOURCE_DIR}/include")
set_target_properties(MaaToolkitMuMuAdbTest PROPERTIES FOLDER Testing)

add_test(NAME toolkit_mumu_adb COMMAND MaaToolkitMuMuAdbTest)
set_tests_properties(toolkit_mumu_adb PROPERTIES TIMEOUT 25)
