add_executable(AgentFaultServer fault_server.cpp)

target_include_directories(AgentFaultServer PRIVATE ${MAA_PRIVATE_INC} ${MAA_PUBLIC_INC})
target_link_libraries(AgentFaultServer PRIVATE cppzmq-static)

set_target_properties(AgentFaultServer PROPERTIES FOLDER Testing)

install(TARGETS AgentFaultServer RUNTIME DESTINATION bin)

add_executable(AgentImageTransportTesting image_transport.cpp ../../source/AgentCommon/Transceiver.cpp)
target_include_directories(AgentImageTransportTesting PRIVATE ${MAA_PRIVATE_INC} ${MAA_PUBLIC_INC})
target_link_libraries(AgentImageTransportTesting PRIVATE cppzmq-static MaaUtils ${OpenCV_LIBS})
set_target_properties(AgentImageTransportTesting PROPERTIES FOLDER Testing)
add_test(NAME AgentImagePayloadTimeout COMMAND AgentImageTransportTesting)
set_tests_properties(AgentImagePayloadTimeout PROPERTIES TIMEOUT 10)
