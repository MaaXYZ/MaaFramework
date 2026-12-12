file(
    GLOB_RECURSE
    pipeline_testing_src
    *.cpp
    *.h
    *.hpp)
list(FILTER pipeline_testing_src EXCLUDE REGEX "mock_backend")

add_executable(PipelineTesting ${pipeline_testing_src})

target_link_libraries(PipelineTesting MaaFramework)

# Exercise the private framework classes and real inference sessions without exporting
# internal APIs from MaaFramework just for tests.
target_sources(PipelineTesting PRIVATE
    ../../source/MaaFramework/Backend/BackendPlugin.cpp
    ../../source/MaaFramework/Resource/BackendInferenceSession.cpp
    ../../source/MaaFramework/Resource/FastDeployOCRSession.cpp
    ../../source/MaaFramework/Resource/InferenceResMgr.cpp
    ../../source/MaaFramework/Resource/OrtSession.cpp
    ../../source/MaaFramework/Tasker/RuntimeCache.cpp
    ../../source/MaaFramework/Vision/NeuralNetworkClassifier.cpp
    ../../source/MaaFramework/Vision/NeuralNetworkDetector.cpp
    ../../source/MaaFramework/Vision/OCRBatcher.cpp
    ../../source/MaaFramework/Vision/OCRCondition.cpp
    ../../source/MaaFramework/Vision/OCRer.cpp
    ../../source/MaaFramework/Vision/VisionBase.cpp
    ../../source/MaaFramework/Global/OptionMgr.cpp)
target_include_directories(PipelineTesting PRIVATE ../../source/MaaFramework ${MAA_PRIVATE_INC})
# BackendPlugin.cpp is compiled into this executable as well as into libMaaFramework. Linking a shared library
# tolerates the unresolved dlopen/dlsym/dlclose, linking an executable does not, so the test target has to name
# libdl itself; CMAKE_DL_LIBS is "dl" on Linux and empty on MSVC. Same treatment as PluginLifecycleTesting.
target_link_libraries(PipelineTesting MaaUtils ${OpenCV_LIBS} fastdeploy_ppocr ONNXRuntime::ONNXRuntime Boost::regex HeaderOnlyLibraries ${CMAKE_DL_LIBS})

# Stage the issue corpus and models in the build tree, leaving the data submodule clean.
set(ocr_regression_dir ${CMAKE_CURRENT_BINARY_DIR}/OCRRegression)
add_custom_target(OCRRegressionResource ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            ${CMAKE_SOURCE_DIR}/test/TestingDataSet/OCRRegression ${ocr_regression_dir}
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            ${CMAKE_SOURCE_DIR}/test/TestingDataSet/MaaCommonAssets/OCR/ppocr_v4/zh_cn
            ${ocr_regression_dir}/resource/model/ocr)
set_target_properties(OCRRegressionResource PROPERTIES FOLDER Testing)

add_library(MaaMockBackend SHARED mock_backend/MockBackend.cpp)
target_include_directories(MaaMockBackend PRIVATE ${MAA_PUBLIC_INC})
target_compile_definitions(MaaMockBackend PRIVATE MAA_BACKEND_EXPORTS)
target_compile_features(MaaMockBackend PRIVATE cxx_std_20)
if(NOT MSVC)
    set_target_properties(
        MaaMockBackend
        PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN YES
    )
endif()
set_target_properties(
    MaaMockBackend
    PROPERTIES
        FOLDER Testing
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/mock_extensions/mock_backend"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/mock_extensions/mock_backend"
)
foreach(_cfg IN ITEMS Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${_cfg}" _cfg_upper)
    set_target_properties(
        MaaMockBackend
        PROPERTIES
            "RUNTIME_OUTPUT_DIRECTORY_${_cfg_upper}" "${CMAKE_BINARY_DIR}/bin/${_cfg}/mock_extensions/mock_backend"
            "LIBRARY_OUTPUT_DIRECTORY_${_cfg_upper}" "${CMAKE_BINARY_DIR}/bin/${_cfg}/mock_extensions/mock_backend"
    )
endforeach()

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|ARM64|aarch64)$")
    set(MAA_MOCK_BACKEND_ARCH "arm64")
else()
    set(MAA_MOCK_BACKEND_ARCH "x64")
endif()
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/mock_backend/manifest.json.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/mock_manifest.json.in"
    @ONLY
)
file(
    GENERATE
    OUTPUT "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/mock_extensions/mock_backend/manifest.json"
    INPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/mock_manifest.json.in"
)

add_dependencies(PipelineTesting MaaFramework MaaMockBackend PipelineSmokingResource OCRRegressionResource)
set_target_properties(PipelineTesting PROPERTIES FOLDER Testing)

install(TARGETS PipelineTesting RUNTIME DESTINATION bin)
install(
    TARGETS MaaMockBackend
    RUNTIME DESTINATION test/mock_extensions/mock_backend
    LIBRARY DESTINATION test/mock_extensions/mock_backend
)
install(
    FILES "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/mock_extensions/mock_backend/manifest.json"
    DESTINATION test/mock_extensions/mock_backend
)
install(DIRECTORY resource/NeuralNetworkCache DESTINATION test)
install(DIRECTORY ${ocr_regression_dir} DESTINATION test)
install(DIRECTORY resources/PostStopInterrupt DESTINATION test)

if(WIN32)
    install(FILES $<TARGET_PDB_FILE:PipelineTesting> DESTINATION symbol OPTIONAL)
endif()
