cmake_minimum_required(VERSION 3.28)

project(MaaFw)

set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

include(source/MaaUtils/MaaUtils.cmake)

option(WITH_MAA_AGENT "build with MaaAgent" ON)

option(WITH_ADB_CONTROLLER "build with adb controller" ON)
option(WITH_WIN32_CONTROLLER "build with win32 controller" ON)
option(WITH_PLAYCOVER_CONTROLLER "build with PlayCover controller for macOS" ON)
option(WITH_MACOS_CONTROLLER "build with macOS controller" ON)
option(WITH_LINUX_CONTROLLER "build with Linux controller" ON)
option(WITH_BROWSER_CONTROLLER "build with Chrome browser controller" ON)
option(WITH_IOS_CONTROLLER "build with iOS controller via XDeviceBridge" ON)
option(WITH_HARMONYOS_CONTROLLER "build with HarmonyOS controller via HDC" ON)
option(WITH_ANDROID_NATIVE_CONTROLLER "build with Android native controller" ON)
option(WITH_GAMEPAD_CONTROLLER "build with virtual gamepad controller for Windows" ON)
option(WITH_CUSTOM_CONTROLLER "build with custom controller" ON)
option(WITH_IPC_CONTROLLER "build with IPC controller" ${WITH_MAA_AGENT})
option(WITH_DBG_CONTROLLER "build with debug controller" OFF)
option(WITH_RECORD_CONTROLLER "build with record controller for recording" ON)
option(WITH_REPLAY_CONTROLLER "build with replay controller" ON)

option(WITH_NODEJS_BINDING "build with nodejs binding" OFF)
option(WITH_QUICKJS_BINDING "build with quickjs binding" OFF)

option(WITH_NCNN "build with ncnn inference backend (Android only)" ${ANDROID})

option(BUILD_SAMPLE "build a demo" OFF)
option(BUILD_PIPELINE_TESTING "build pipeline testing" OFF)
option(BUILD_DLOPEN_TESTING "build dlopen testing" OFF)
option(BUILD_NODE_TEST "build node test" OFF)
option(BUILD_MACOS_TEST "build macOS test" OFF)
option(BUILD_LINUX_TEST "build Linux test" OFF)
option(BUILD_IOS_TEST "build iOS test" OFF)
option(BUILD_HARMONYOS_TEST "build HarmonyOS control-unit tests" OFF)
option(BUILD_ADB_PIPE_TESTING "build POSIX ADB child-pipe regression tests" OFF)
option(BUILD_TOOLKIT_VBOX_TESTING "build VBox emulator discovery regression tests" OFF)
option(BUILD_TOOLKIT_MUMU_TESTING "build MuMu ADB discovery regression tests" OFF)

option(ENABLE_CCACHE "enable ccache if possible" ON)
option(ENABLE_HASH_VERSION "enable hash version from git" OFF)

# option(ENABLE_CPP20_MODULES "enable C++20 modules" ON)
set(MAA_PUBLIC_INC ${CMAKE_SOURCE_DIR}/include)
set(MAA_PRIVATE_INC ${CMAKE_SOURCE_DIR}/source/include)

# Disable unavailable options
if(NOT WITH_REPLAY_CONTROLLER)
    message(STATUS "Replay controller is disabled, disable BUILD_PIPELINE_TESTING")
    set(BUILD_PIPELINE_TESTING OFF)
endif()

if(NOT WITH_IOS_CONTROLLER)
    message(STATUS "iOS controller is disabled, disable BUILD_IOS_TEST")
    set(BUILD_IOS_TEST OFF)
endif()

if(ANDROID)
    set(WITH_BROWSER_CONTROLLER OFF)
endif()

if(WITH_HARMONYOS_CONTROLLER AND ANDROID)
    message(STATUS "HarmonyOS HDC controller is host-side only, disable WITH_HARMONYOS_CONTROLLER for Android")
    set(WITH_HARMONYOS_CONTROLLER OFF)
endif()

if(NOT WITH_HARMONYOS_CONTROLLER)
    message(STATUS "HarmonyOS controller is disabled, disable BUILD_HARMONYOS_TEST")
    set(BUILD_HARMONYOS_TEST OFF)
endif()

# check options
if(BUILD_PIPELINE_TESTING AND NOT WITH_DBG_CONTROLLER)
    message(FATAL_ERROR
            "BUILD_PIPELINE_TESTING requires WITH_DBG_CONTROLLER because PipelineTesting uses the debug controller. "
            "Please configure with -DWITH_DBG_CONTROLLER=ON or -DBUILD_PIPELINE_TESTING=OFF.")
endif()

if(WITH_WIN32_CONTROLLER AND NOT WIN32)
    message(STATUS "Not on Windows, disable WITH_WIN32_CONTROLLER")
    set(WITH_WIN32_CONTROLLER OFF)
endif()

if(WITH_PLAYCOVER_CONTROLLER AND NOT APPLE)
    message(STATUS "Not on macOS, disable WITH_PLAYCOVER_CONTROLLER")
    set(WITH_PLAYCOVER_CONTROLLER OFF)
endif()

if(WITH_MACOS_CONTROLLER AND NOT APPLE)
    message(STATUS "Not on macOS, disable WITH_MACOS_CONTROLLER")
    set(WITH_MACOS_CONTROLLER OFF)
endif()

if (WITH_LINUX_CONTROLLER AND (NOT LINUX OR ANDROID))
    message(STATUS "Not on Linux, disable WITH_LINUX_CONTROLLER")
    set(WITH_LINUX_CONTROLLER OFF)
endif ()

if(WITH_ANDROID_NATIVE_CONTROLLER AND NOT ANDROID)
    message(STATUS "Not on Android, disable WITH_ANDROID_NATIVE_CONTROLLER")
    set(WITH_ANDROID_NATIVE_CONTROLLER OFF)
endif()

if(WITH_GAMEPAD_CONTROLLER AND NOT WIN32)
    message(STATUS "Not on Windows, disable WITH_GAMEPAD_CONTROLLER")
    set(WITH_GAMEPAD_CONTROLLER OFF)
endif()

if(WITH_MAA_AGENT OR WITH_IPC_CONTROLLER)
    find_package(cppzmq REQUIRED)
endif()

add_subdirectory(3rdparty)
add_subdirectory(source)
add_subdirectory(tools)

target_include_directories(
    MaaUtils
    PUBLIC $<BUILD_INTERFACE:${MAAUTILS_DIR}/include> $<INSTALL_INTERFACE:include>)
# Both public C++ interfaces include UTF-8 meojson headers.
foreach(target MaaUtils MaaControlUnit)
    target_compile_options(${target} INTERFACE $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/utf-8>)
endforeach()
# MaaUtils public headers expose Boost and OpenCV types.
target_link_libraries(
    MaaUtils PUBLIC Boost::headers Boost::system ${OpenCV_LIBS})

if(LINUX)
    find_package(Threads REQUIRED)
    target_link_libraries(MaaUtils PUBLIC Threads::Threads)
endif()

if(BUILD_SAMPLE)
    add_subdirectory(sample/cpp)
endif()

if(BUILD_PIPELINE_TESTING)
    enable_testing()
    add_subdirectory(test/plugin)
    add_subdirectory(test/pipeline)
    add_subdirectory(test/TestingDataSet)
    add_subdirectory(test/wechat_ocr)
    if(WITH_MAA_AGENT)
        add_subdirectory(test/agent)
    endif()
endif()

if(BUILD_DLOPEN_TESTING)
    add_subdirectory(test/dlopen)
endif()

if(BUILD_ADB_PIPE_TESTING)
    if(NOT UNIX OR ANDROID OR NOT WITH_ADB_CONTROLLER)
        message(FATAL_ERROR "BUILD_ADB_PIPE_TESTING requires a POSIX host and WITH_ADB_CONTROLLER")
    endif()
    enable_testing()
    add_subdirectory(test/adb_pipe)
endif()

if(BUILD_TOOLKIT_VBOX_TESTING)
    enable_testing()
    add_subdirectory(test/toolkit_vbox)
endif()

if(BUILD_TOOLKIT_MUMU_TESTING)
    enable_testing()
    add_subdirectory(test/toolkit_mumu)
endif()

if(BUILD_NODE_TEST)
    add_subdirectory(tools/NodeTest)
endif()

if(BUILD_MACOS_TEST)
    enable_testing()
    add_subdirectory(test/macos_test)
endif()

if (BUILD_LINUX_TEST)
    enable_testing()
    add_subdirectory(test/linux_test)
endif ()

if(BUILD_IOS_TEST)
    enable_testing()
    add_subdirectory(test/ios_test)
endif()

if(BUILD_HARMONYOS_TEST)
    enable_testing()
    add_subdirectory(test/harmonyos_test)
endif()

option(BUILD_WIN32_GEOMETRY_TESTING "build Windows window geometry regression tests" OFF)
if(WIN32 AND BUILD_WIN32_GEOMETRY_TESTING)
    enable_testing()
    add_subdirectory(test/win32_test/window_geometry)
endif()

maadeps_install(bin)

install(
    TARGETS MaaUtils MaaControlUnit
    EXPORT MaaFrameworkTargets
    RUNTIME DESTINATION bin
    LIBRARY DESTINATION bin
    ARCHIVE DESTINATION lib
)

install(DIRECTORY "${MAAUTILS_DIR}/include/MaaUtils" DESTINATION "include")
install(DIRECTORY "${MAAUTILS_DIR}/include/meojson" DESTINATION "include")

if(WIN32)
    install(FILES $<TARGET_PDB_FILE:MaaUtils> $<TARGET_PDB_FILE:MaaControlUnit> DESTINATION symbol OPTIONAL)
endif()

install(
    EXPORT MaaFrameworkTargets
    FILE MaaFramework.cmake
    NAMESPACE MaaFramework::
    DESTINATION "share/cmake/MaaFramework")

if(WITH_MAA_AGENT)
    install(
        EXPORT MaaAgentServerTargets
        FILE MaaAgentServer.cmake
        NAMESPACE MaaAgentServer::
        DESTINATION "share/cmake/MaaAgentServer")
endif()

include(CMakePackageConfigHelpers)

configure_package_config_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/MaaFrameworkConfig.cmake.in "MaaFrameworkConfig.cmake"
    INSTALL_DESTINATION share/cmake/MaaFramework)
configure_package_config_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/MaaAgentServerConfig.cmake.in "MaaAgentServerConfig.cmake"
    INSTALL_DESTINATION share/cmake/MaaAgentServer)

install(FILES "${CMAKE_CURRENT_BINARY_DIR}/MaaFrameworkConfig.cmake"
    DESTINATION share/cmake/MaaFramework)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/MaaAgentServerConfig.cmake"
    DESTINATION share/cmake/MaaAgentServer)

if(EXISTS ${CMAKE_CURRENT_LIST_DIR}/export_targets.cmake)
    message("Load export_targets.cmake")
    include(${CMAKE_CURRENT_LIST_DIR}/export_targets.cmake)

    # cmake-format: off
    #
    # specify export compile commands for target like this
    #
    # if(TARGET sample_maapp_coro)
    # set_target_properties(sample_maapp_coro PROPERTIES EXPORT_COMPILE_COMMANDS ON)
    # endif()
    #
    # cmake-format: on
endif()
