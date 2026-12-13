file(GLOB_RECURSE maa_harmonyos_control_unit_src *.h *.hpp *.cpp)
file(GLOB_RECURSE maa_harmonyos_control_unit_header ${MAA_PUBLIC_INC}/MaaControlUnit/HarmonyOSControlUnitAPI.h)

add_control_unit(MaaHarmonyOSControlUnit ${maa_harmonyos_control_unit_src} ${maa_harmonyos_control_unit_header})
