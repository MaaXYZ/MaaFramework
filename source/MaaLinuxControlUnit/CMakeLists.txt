file(GLOB_RECURSE maa_linux_control_unit_src *.h *.hpp *.cpp Wayland/Protocol/*.c)
file(GLOB_RECURSE maa_linux_control_unit_header ${MAA_PUBLIC_INC}/MaaControlUnit/LinuxControlUnitAPI.h ${MAA_PUBLIC_INC}/MaaControlUnit/ControlUnitAPI.h)
file(GLOB_RECURSE maa_linux_control_unit_compat_src Compat/*.cpp)
list(REMOVE_ITEM maa_linux_control_unit_src ${maa_linux_control_unit_compat_src})
find_program(WAYLAND_SCANNER NAMES wayland-scanner NO_CMAKE_FIND_ROOT_PATH REQUIRED)
set(weston_capture_xml ${CMAKE_CURRENT_SOURCE_DIR}/Wayland/Protocol/weston-output-capture.xml)
set(weston_capture_header ${CMAKE_CURRENT_BINARY_DIR}/weston-output-capture.h)
set(weston_capture_source ${CMAKE_CURRENT_BINARY_DIR}/weston-output-capture.c)
add_custom_command(
    OUTPUT ${weston_capture_header} ${weston_capture_source}
    COMMAND ${WAYLAND_SCANNER} client-header ${weston_capture_xml} ${weston_capture_header}
    COMMAND ${WAYLAND_SCANNER} private-code ${weston_capture_xml} ${weston_capture_source}
    DEPENDS ${weston_capture_xml}
    VERBATIM
)
set(maa_linux_control_unit_src_c99
        ${CMAKE_CURRENT_SOURCE_DIR}/Manager/LinuxControlUnitMgr.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Screencap/PipeWireScreencap.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Screencap/PipeWireScreencap.h
        ${CMAKE_CURRENT_SOURCE_DIR}/Input/EiInput.cpp
)

add_control_unit(MaaLinuxControlUnit ${maa_linux_control_unit_src} ${maa_linux_control_unit_header}
    ${weston_capture_header} ${weston_capture_source})
target_include_directories(MaaLinuxControlUnit PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
add_control_unit(MaaWlRootsControlUnit ${CMAKE_CURRENT_SOURCE_DIR}/Compat/WlRootsControlUnitCompat.cpp)
add_control_unit(MaaKWinControlUnit ${CMAKE_CURRENT_SOURCE_DIR}/Compat/KWinControlUnitCompat.cpp)

# Wayland and FFI
find_library(Wayland_LIBS wayland-client)
find_library(FFI_LIBS ffi)
target_link_libraries(MaaLinuxControlUnit PRIVATE HeaderOnlyLibraries Boost::system ${Wayland_LIBS} ${FFI_LIBS})
target_link_libraries(MaaWlRootsControlUnit PRIVATE MaaLinuxControlUnit)
target_link_libraries(MaaKWinControlUnit PRIVATE MaaToolkit MaaLinuxControlUnit)

# PipeWire
set(PIPEWIRE_ABS_LIB)
find_package(PkgConfig QUIET)
if (PkgConfig_FOUND)
    pkg_check_modules(PIPEWIRE QUIET libpipewire-0.3)
endif ()
if (PIPEWIRE_FOUND)
    # Search inside the sysroot (default CMAKE_FIND_ROOT_PATH behavior). In CI,
    # the ARM64 .deb packages are extracted and injected directly into the x-tools
    # sysroot, so the libraries are found naturally under <sysroot>/usr/lib/.
    find_library(PIPEWIRE_ABS_LIB
            NAMES pipewire-0.3
            PATHS ${PIPEWIRE_LIBRARY_DIRS} /usr/lib)
endif ()
if (PIPEWIRE_ABS_LIB)
    message(STATUS "MaaLinuxControlUnit: PipeWire absolute path: ${PIPEWIRE_ABS_LIB}")
    target_include_directories(MaaLinuxControlUnit PRIVATE ${PIPEWIRE_INCLUDE_DIRS})
    target_link_libraries(MaaLinuxControlUnit PRIVATE ${PIPEWIRE_ABS_LIB})
else ()
    message(FATAL_ERROR "MaaLinuxControlUnit: PipeWire not found on this platform")
endif ()

# libei (EIS input)
set(LIBEI_ABS_LIB)
if (PkgConfig_FOUND)
    pkg_check_modules(LIBEI QUIET libei-1.0)
endif ()
if (LIBEI_FOUND)
    find_library(LIBEI_ABS_LIB
            NAMES ei
            PATHS ${LIBEI_LIBRARY_DIRS} /usr/lib)
endif ()
if (LIBEI_ABS_LIB)
    message(STATUS "MaaLinuxControlUnit: libei absolute path: ${LIBEI_ABS_LIB}")
    target_include_directories(MaaLinuxControlUnit PRIVATE ${LIBEI_INCLUDE_DIRS})
    target_link_libraries(MaaLinuxControlUnit PRIVATE ${LIBEI_ABS_LIB})
    if (LIBEI_VERSION VERSION_LESS "1.6.0")
        message(FATAL_ERROR "MaaLinuxControlUnit: libei ${LIBEI_VERSION} is too old, >= 1.6.0 required")
    endif ()
else ()
    message(FATAL_ERROR "MaaLinuxControlUnit: libei not found on this platform")
endif ()

set_source_files_properties(${maa_linux_control_unit_src_c99}
        PROPERTIES COMPILE_OPTIONS "-Wno-c99-extensions;-Wno-gnu-statement-expression-from-macro-expansion;-Wno-gnu-zero-variadic-macro-arguments;-Wno-gnu-case-range;-Wno-sign-compare"
)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${maa_linux_control_unit_src} ${maa_linux_control_unit_compat_src})
