add_executable(AgentFaultServer fault_server.cpp)

target_include_directories(AgentFaultServer PRIVATE ${MAA_PRIVATE_INC} ${MAA_PUBLIC_INC})
target_link_libraries(AgentFaultServer PRIVATE cppzmq-static)

add_executable(AgentTransceiverTest transceiver_test.cpp ../../source/AgentCommon/Transceiver.cpp)
target_include_directories(AgentTransceiverTest PRIVATE ${MAA_PRIVATE_INC} ${MAA_PUBLIC_INC})
target_link_libraries(AgentTransceiverTest PRIVATE cppzmq-static MaaUtils ${OpenCV_LIBS})
if(WIN32)
    target_sources(AgentTransceiverTest PRIVATE ipc_socket_file_test.cpp)
    target_link_libraries(AgentTransceiverTest PRIVATE ws2_32)
endif()

set_target_properties(AgentFaultServer AgentTransceiverTest PROPERTIES FOLDER Testing)

install(TARGETS AgentFaultServer AgentTransceiverTest RUNTIME DESTINATION bin)
