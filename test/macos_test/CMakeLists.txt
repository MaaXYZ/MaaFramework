add_executable(macos_test
    MacOSTestGUI.h MacOSTestGUI.mm
    main.cpp
)

configure_file(${CMAKE_CURRENT_SOURCE_DIR}/pipeline.json ${CMAKE_BINARY_DIR}/resources/macos_test/pipeline/pipeline.json COPYONLY)

add_custom_command(
    OUTPUT ${CMAKE_BINARY_DIR}/resources/macos_test/image/Bee.png
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/GenerateBee.py
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/resources/macos_test/image
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/GenerateBee.py
)
add_custom_target(generate_bee_png DEPENDS ${CMAKE_BINARY_DIR}/resources/macos_test/image/Bee.png)
add_dependencies(macos_test generate_bee_png)

target_compile_options(macos_test PRIVATE -Wno-error -Wno-unused-parameter -Wno-unused-variable)

find_library(CORE_GRAPHICS CoreGraphics REQUIRED)
find_library(APPLICATION_SERVICES ApplicationServices REQUIRED)
find_library(FOUNDATION Foundation REQUIRED)
find_library(APPKIT AppKit REQUIRED)
find_library(CARBON Carbon REQUIRED)
target_link_libraries(macos_test MaaFramework MaaToolkit ${CORE_GRAPHICS} ${APPLICATION_SERVICES} ${FOUNDATION} ${APPKIT} ${CARBON})

if(WITH_MACOS_CONTROLLER)
    add_executable(macos_gesture_test GestureTest.cpp)
    add_test(NAME macos_gesture COMMAND macos_gesture_test)
    set_tests_properties(macos_gesture PROPERTIES TIMEOUT 30)
    target_include_directories(macos_gesture_test PRIVATE
        ${PROJECT_SOURCE_DIR}/source/MaaFramework ${PROJECT_SOURCE_DIR}/source/MaaMacOSControlUnit ${MAA_PRIVATE_INC})
    target_link_libraries(macos_gesture_test PRIVATE MaaFramework MaaMacOSControlUnit MaaUtils HeaderOnlyLibraries ${OpenCV_LIBS})
endif()
