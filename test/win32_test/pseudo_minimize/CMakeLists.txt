cmake_minimum_required(VERSION 3.28)
project(PseudoMinimizeTest LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "Pseudo-minimize tests require Windows")
endif()

get_filename_component(MAA_SOURCE_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(MAA_UTILS_ROOT "${MAA_SOURCE_ROOT}/source/MaaUtils" CACHE PATH "MaaUtils source directory")

add_executable(pseudo_minimize_test
    pseudo_minimize_test.cpp
    "${MAA_SOURCE_ROOT}/source/MaaWin32ControlUnit/Base/WindowState.cpp"
    "${MAA_SOURCE_ROOT}/source/MaaWin32ControlUnit/Screencap/PseudoMinimizeHelper.cpp")
target_compile_features(pseudo_minimize_test PRIVATE cxx_std_20)
target_compile_definitions(pseudo_minimize_test PRIVATE UNICODE _UNICODE NOMINMAX)
target_include_directories(pseudo_minimize_test BEFORE PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../window_geometry/logging"
    "${MAA_SOURCE_ROOT}/include"
    "${MAA_SOURCE_ROOT}/source/include"
    "${MAA_SOURCE_ROOT}/source/MaaWin32ControlUnit"
    "${MAA_UTILS_ROOT}/include")
target_link_libraries(pseudo_minimize_test PRIVATE User32)
if(MSVC)
    target_compile_options(pseudo_minimize_test PRIVATE /W4 /WX /utf-8)
endif()

enable_testing()
add_test(NAME pseudo_minimize COMMAND pseudo_minimize_test)
set_tests_properties(pseudo_minimize PROPERTIES TIMEOUT 30)
