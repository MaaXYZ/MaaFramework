add_control_unit(MaaIpcControlUnit
    IpcControlUnit.cpp
    ../AgentCommon/Transceiver.cpp
    ../ControlCommon/ControlTransport.cpp)
target_link_libraries(MaaIpcControlUnit PRIVATE cppzmq-static)
