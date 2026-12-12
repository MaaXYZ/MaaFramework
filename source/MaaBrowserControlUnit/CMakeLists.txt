file(GLOB_RECURSE maa_browser_control_unit_src *.h *.cpp)
add_control_unit(MaaBrowserControlUnit ${maa_browser_control_unit_src} ${MAA_PUBLIC_INC}/MaaControlUnit/BrowserControlUnitAPI.h)
target_link_libraries(MaaBrowserControlUnit PRIVATE ixwebsocket)
