find_package(OpenVINO QUIET CONFIG COMPONENTS Runtime)

if(NOT OpenVINO_FOUND)
    message(STATUS "OpenVINO not found; MaaOpenVino extension target will not be defined")
    return()
endif()

add_library(
    MaaOpenVino
    SHARED
    EXCLUDE_FROM_ALL
    MaaBackendAdapter.cpp
    OpenVinoRuntime.cpp
    OpenVinoRuntime.h
)

target_include_directories(MaaOpenVino PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${MAA_PUBLIC_INC})
target_compile_definitions(MaaOpenVino PRIVATE MAA_OPENVINO_EXPORTS)
target_compile_features(MaaOpenVino PRIVATE cxx_std_20)

foreach(_ov_target IN ITEMS openvino::runtime TBB::tbb TBB::tbbmalloc TBB::tbbmalloc_proxy)
    if(TARGET ${_ov_target})
        set_target_properties(${_ov_target} PROPERTIES MAP_IMPORTED_CONFIG_DEBUG "Release")
        set_target_properties(${_ov_target} PROPERTIES MAP_IMPORTED_CONFIG_RELWITHDEBINFO "Release")
    endif()
endforeach()

target_link_libraries(MaaOpenVino PRIVATE openvino::runtime)

if(MSVC)
    # config.cmake adds _DEBUG;MAA_DEBUG at directory scope; remove it here because OpenVINO
    # ships only Release import targets and MaaOpenVino must link the Release CRT (/MD).
    get_directory_property(_ov_dir_defs COMPILE_DEFINITIONS)
    list(FILTER _ov_dir_defs EXCLUDE REGEX "(_DEBUG|MAA_DEBUG)")
    set_directory_properties(PROPERTIES COMPILE_DEFINITIONS "${_ov_dir_defs}")

    set_target_properties(MaaOpenVino PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
    target_compile_definitions(MaaOpenVino PRIVATE $<$<CONFIG:Debug>:NDEBUG>)
else()
    set_target_properties(
        MaaOpenVino
        PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN YES
    )
endif()

set_target_properties(
    MaaOpenVino
    PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/extensions/openvino"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/extensions/openvino"
)
foreach(_cfg IN ITEMS Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${_cfg}" _cfg_upper)
    set_target_properties(
        MaaOpenVino
        PROPERTIES
            "RUNTIME_OUTPUT_DIRECTORY_${_cfg_upper}" "${CMAKE_BINARY_DIR}/bin/${_cfg}/extensions/openvino"
            "LIBRARY_OUTPUT_DIRECTORY_${_cfg_upper}" "${CMAKE_BINARY_DIR}/bin/${_cfg}/extensions/openvino"
    )
endforeach()

set(MAA_OPENVINO_BACKEND_ABI_VERSION 1)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|ARM64|aarch64)$")
    set(MAA_OPENVINO_ARCH "arm64")
else()
    set(MAA_OPENVINO_ARCH "x64")
endif()

set(_ov_preload_list "")
if(WIN32)
    set(_ov_runtime_names
        openvino.dll
        openvino_intel_cpu_plugin.dll
        openvino_intel_npu_plugin.dll
        openvino_intel_npu_compiler.dll
        openvino_onnx_frontend.dll
        openvino_ir_frontend.dll
        tbb12.dll
        tbbbind_2_5.dll
        tbbmalloc.dll
        tbbmalloc_proxy.dll
    )
    set(_ov_preload_json_items "\"tbb12.dll\"" "\"tbbbind_2_5.dll\"" "\"openvino.dll\"")
    string(JOIN ", " MAA_OPENVINO_PRELOAD_JSON ${_ov_preload_json_items})
    set(MAA_OPENVINO_CPU_PLUGIN "openvino_intel_cpu_plugin.dll")
    set(MAA_OPENVINO_NPU_PLUGIN "openvino_intel_npu_plugin.dll")

    get_filename_component(_ov_runtime_dir "${OpenVINO_DIR}/../libs" REALPATH)
    foreach(_dll IN LISTS _ov_runtime_names)
        if(EXISTS "${_ov_runtime_dir}/${_dll}")
            list(APPEND _ov_preload_list "${_ov_runtime_dir}/${_dll}")
        endif()
    endforeach()
else()
    set(MAA_OPENVINO_PRELOAD_JSON "\"libopenvino.so\"")
    set(MAA_OPENVINO_CPU_PLUGIN "libopenvino_intel_cpu_plugin.so")
    set(MAA_OPENVINO_NPU_PLUGIN "libopenvino_intel_npu_plugin.so")
endif()

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins.xml.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/plugins.xml"
    @ONLY
)
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/manifest.json.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/manifest.json.in"
    @ONLY
)
file(
    GENERATE
    OUTPUT "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/extensions/openvino/manifest.json"
    INPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/manifest.json.in"
)

add_custom_command(
    TARGET MaaOpenVino
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:MaaOpenVino>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_BINARY_DIR}/generated/plugins.xml" "$<TARGET_FILE_DIR:MaaOpenVino>/plugins.xml"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_ov_preload_list} "$<TARGET_FILE_DIR:MaaOpenVino>"
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:MaaFramework>/extensions/openvino"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "$<TARGET_FILE_DIR:MaaOpenVino>" "$<TARGET_FILE_DIR:MaaFramework>/extensions/openvino"
)

install(
    TARGETS MaaOpenVino
    RUNTIME DESTINATION bin/extensions/openvino
    COMPONENT OpenVINOExtension
    EXCLUDE_FROM_ALL
    LIBRARY DESTINATION bin/extensions/openvino
    COMPONENT OpenVINOExtension
    EXCLUDE_FROM_ALL
)
install(
    FILES
        "${CMAKE_CURRENT_BINARY_DIR}/generated/plugins.xml"
        "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/extensions/openvino/manifest.json"
        ${_ov_preload_list}
    DESTINATION bin/extensions/openvino
    COMPONENT OpenVINOExtension
    EXCLUDE_FROM_ALL
)

file(
    GLOB _ov_license_files
    LIST_DIRECTORIES false
    "${OpenVINO_DIR}/../licensing/*"
    "${OpenVINO_DIR}/../docs/licensing/*"
    "${OpenVINO_DIR}/../*.dist-info/licenses/LICENSE"
    "${OpenVINO_DIR}/../*.dist-info/licenses/licensing/*"
    "${OpenVINO_DIR}/../../licensing/*"
    "${OpenVINO_DIR}/../../docs/licensing/*"
    "${OpenVINO_DIR}/../../*.dist-info/licenses/LICENSE"
    "${OpenVINO_DIR}/../../*.dist-info/licenses/licensing/*"
)
if(_ov_license_files)
    install(
        FILES ${_ov_license_files}
        DESTINATION bin/extensions/openvino/licenses
        COMPONENT OpenVINOExtension
        EXCLUDE_FROM_ALL
    )
endif()
