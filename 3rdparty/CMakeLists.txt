add_library(HeaderOnlyLibraries INTERFACE)
target_include_directories(HeaderOnlyLibraries INTERFACE include)

add_library(EmulatorExtras INTERFACE)
target_include_directories(EmulatorExtras INTERFACE EmulatorExtras)

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/MaaAgentBinary/README.md)
    add_custom_target(AgentBinary ALL DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/MaaAgentBinary)

    # set_property( TARGET AgentBinary APPEND PROPERTY ADDITIONAL_CLEAN_FILES
    # ${CMAKE_CURRENT_SOURCE_DIR}/MaaAgentBinary)
    set_target_properties(AgentBinary PROPERTIES FOLDER Assets)
    install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/MaaAgentBinary DESTINATION share)
else()
    message(STATUS "MaaAgentBinary not found, skipping")
endif()

if(WITH_BROWSER_CONTROLLER)
    block()
        set(BUILD_SHARED_LIBS OFF)
        set(USE_TLS OFF)
        set(USE_ZLIB OFF)
        set(USE_ASYNC_DNS OFF)
        set(IXWEBSOCKET_INSTALL OFF)
        set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
        add_subdirectory(IXWebSocket EXCLUDE_FROM_ALL SYSTEM)
        target_compile_options(ixwebsocket PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/WX-,-Wno-error>)
    endblock()
    install(FILES IXWebSocket/LICENSE.txt IXWebSocket/ixwebsocket/IXBase64.h DESTINATION share/licenses/IXWebSocket)
endif()

if(WITH_QUICKJS_BINDING)
    add_subdirectory(quickjs EXCLUDE_FROM_ALL)
    add_library(qjs_headers INTERFACE)
    target_include_directories(qjs_headers INTERFACE quickjs)

    if(MSVC)
        target_compile_options(
            qjs
            PRIVATE /wd4146
            /wd4668
            /wd4132
            /wd4334
            /wd4702
            /wd4701
            /wd4746
            /wd4244)
    elseif(LINUX)
        target_compile_options(qjs PRIVATE -Wno-error=unused-command-line-argument)
    endif()
endif()

add_custom_target(MaaPlugin ALL DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/MaaPlugin)
set_target_properties(MaaPlugin PROPERTIES FOLDER Assets)
install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/include/MaaPlugin DESTINATION share)
install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/include/MaaPlugin DESTINATION include)
