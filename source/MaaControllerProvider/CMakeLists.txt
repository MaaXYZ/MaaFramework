add_executable(MaaControllerProvider
    main.cpp
    Provider.cpp
    ProviderListener.cpp
    ../AgentCommon/Transceiver.cpp
    ../ControlCommon/ControlTransport.cpp)

target_include_directories(MaaControllerProvider PRIVATE ${MAA_PRIVATE_INC})
target_link_libraries(MaaControllerProvider PRIVATE MaaWin32ControlUnit MaaUtils cppzmq-static bcrypt)

install(TARGETS MaaControllerProvider RUNTIME DESTINATION bin)
install(FILES $<TARGET_PDB_FILE:MaaControllerProvider> DESTINATION symbol OPTIONAL)

if(MSVC)
    include(InstallRequiredSystemLibraries)
endif()
