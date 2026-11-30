add_executable(portal_test portal_test.cpp)
add_executable(pw_screencap_test pw_screencap_test.cpp)

target_link_libraries(portal_test MaaFramework MaaToolkit)
target_link_libraries(pw_screencap_test MaaFramework MaaToolkit)

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(PORTAL_TEST_DBUS REQUIRED IMPORTED_TARGET dbus-1)
pkg_check_modules(PORTAL_TEST_GIO REQUIRED IMPORTED_TARGET gio-2.0)
add_executable(portal_fd_test portal_fd_test.cpp)
target_link_libraries(portal_fd_test MaaToolkit PkgConfig::PORTAL_TEST_DBUS PkgConfig::PORTAL_TEST_GIO Threads::Threads)
add_test(NAME portal_cleanup COMMAND portal_fd_test)
set_tests_properties(portal_cleanup PROPERTIES TIMEOUT 180)

add_executable(manager_cleanup_test
    manager_cleanup_test.cpp
    "${CMAKE_SOURCE_DIR}/source/MaaLinuxControlUnit/Manager/LinuxControlUnitMgr.cpp")
# Inject backend failures without a compositor, PipeWire server, or input device.
target_include_directories(manager_cleanup_test BEFORE PRIVATE "${CMAKE_CURRENT_LIST_DIR}/manager_cleanup/support")
target_include_directories(manager_cleanup_test PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_SOURCE_DIR}/source/include"
    "${CMAKE_SOURCE_DIR}/source/MaaLinuxControlUnit")
target_link_libraries(manager_cleanup_test PRIVATE MaaControlUnit ${OpenCV_LIBS})
add_test(NAME manager_cleanup COMMAND manager_cleanup_test)
set_tests_properties(manager_cleanup PROPERTIES TIMEOUT 30)

if(TARGET MaaLinuxControlUnit)
    find_library(WESTON_TEST_WAYLAND_SERVER wayland-server REQUIRED)
    find_path(WESTON_TEST_WAYLAND_INCLUDE_DIR wayland-server.h REQUIRED)
    set(weston_test_protocol "${CMAKE_SOURCE_DIR}/source/MaaLinuxControlUnit/Wayland/Protocol/weston-output-capture.xml")
    add_custom_command(
        OUTPUT weston-output-capture-server.h weston-output-capture-server.c
        COMMAND ${WAYLAND_SCANNER} server-header "${weston_test_protocol}" weston-output-capture-server.h
        COMMAND ${WAYLAND_SCANNER} private-code "${weston_test_protocol}" weston-output-capture-server.c
        DEPENDS "${weston_test_protocol}"
        VERBATIM
    )
    add_executable(weston_screencap_test weston_screencap_test.cpp
        "${CMAKE_CURRENT_BINARY_DIR}/weston-output-capture-server.h"
        "${CMAKE_CURRENT_BINARY_DIR}/weston-output-capture-server.c")
    target_include_directories(weston_screencap_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_include_directories(weston_screencap_test SYSTEM PRIVATE "${WESTON_TEST_WAYLAND_INCLUDE_DIR}")
    target_link_libraries(weston_screencap_test PRIVATE MaaLinuxControlUnit ${WESTON_TEST_WAYLAND_SERVER} ${FFI_LIBS} Threads::Threads)
    add_test(NAME weston_screencap COMMAND weston_screencap_test)
    add_test(NAME weston_screencap_default_socket COMMAND weston_screencap_test --default-socket)
    add_test(NAME weston_screencap_xbgr COMMAND weston_screencap_test --xbgr)
    add_test(NAME weston_screencap_oversized_output COMMAND weston_screencap_test --oversized-output)
    set_tests_properties(
        weston_screencap weston_screencap_default_socket weston_screencap_xbgr weston_screencap_oversized_output
        PROPERTIES TIMEOUT 15)
endif()
