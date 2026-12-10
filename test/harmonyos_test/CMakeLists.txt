add_executable(MaaHarmonyOSUnitTesting main_unit.cpp) target_link_libraries(MaaHarmonyOSUnitTesting PRIVATE MaaHarmonyOSControlUnit) target_include_directories(
    MaaHarmonyOSUnitTesting PRIVATE $ { CMAKE_CURRENT_SOURCE_DIR }) add_test(NAME MaaHarmonyOSUnitTesting COMMAND MaaHarmonyOSUnitTesting)

    add_executable(MaaHarmonyOSFactoryTesting main_factory.cpp) target_link_libraries(MaaHarmonyOSFactoryTesting PRIVATE MaaFramework)
        target_include_directories(MaaHarmonyOSFactoryTesting PRIVATE $ { CMAKE_CURRENT_SOURCE_DIR }) add_test(
            NAME MaaHarmonyOSFactoryTesting COMMAND MaaHarmonyOSFactoryTesting)

            add_executable(MaaHarmonyOSPureTesting main_pure.cpp) target_compile_features(MaaHarmonyOSPureTesting PRIVATE cxx_std_20) target_include_directories(
                MaaHarmonyOSPureTesting PRIVATE $ { CMAKE_CURRENT_SOURCE_DIR } $ { MAA_PRIVATE_INC } $ { MAA_PUBLIC_INC } $ {
                    CMAKE_SOURCE_DIR }
                / source / MaaHarmonyOSControlUnit) add_test(NAME MaaHarmonyOSPureTesting COMMAND MaaHarmonyOSPureTesting)

                add_executable(MaaHarmonyOSFakeHdc fake_hdc.cpp) target_compile_features(
                    MaaHarmonyOSFakeHdc PRIVATE cxx_std_20) target_link_libraries(MaaHarmonyOSFakeHdc PRIVATE MaaUtils $ { OpenCV_LIBS })

                    add_executable(MaaHarmonyOSFakeTesting main_fake.cpp) target_compile_features(
                        MaaHarmonyOSFakeTesting PRIVATE
                            cxx_std_20) target_link_libraries(MaaHarmonyOSFakeTesting PRIVATE MaaHarmonyOSControlUnit MaaFramework MaaUtils)
                        target_include_directories(MaaHarmonyOSFakeTesting PRIVATE $ { CMAKE_CURRENT_SOURCE_DIR }) add_dependencies(
                            MaaHarmonyOSFakeTesting MaaHarmonyOSFakeHdc)

                            add_executable(MaaHarmonyOSToolkitTesting main_toolkit.cpp) target_compile_features(
                                MaaHarmonyOSToolkitTesting PRIVATE
                                    cxx_std_20) target_link_libraries(MaaHarmonyOSToolkitTesting PRIVATE MaaToolkit MaaFramework MaaUtils)
                                target_include_directories(MaaHarmonyOSToolkitTesting PRIVATE $ { CMAKE_CURRENT_SOURCE_DIR })
                                    add_dependencies(MaaHarmonyOSToolkitTesting MaaHarmonyOSFakeHdc) add_test(
                                        NAME MaaHarmonyOSToolkitTesting COMMAND MaaHarmonyOSToolkitTesting
                                            $<TARGET_FILE : MaaHarmonyOSFakeHdc>)
                                        set_tests_properties(
                                            MaaHarmonyOSToolkitTesting PROPERTIES TIMEOUT 30 RUN_SERIAL TRUE ENVIRONMENT_MODIFICATION
                                            "PATH=path_list_prepend:$<TARGET_FILE_DIR:MaaHarmonyOSFakeHdc>")

                                            add_executable(MaaHarmonyOSPipelineTesting main_pipeline.cpp) target_compile_features(
                                                MaaHarmonyOSPipelineTesting PRIVATE cxx_std_20)
                                                target_link_libraries(
                                                    MaaHarmonyOSPipelineTesting PRIVATE MaaHarmonyOSControlUnit MaaFramework MaaUtils $ {
                                                        OpenCV_LIBS })
                                                    target_include_directories(
                                                        MaaHarmonyOSPipelineTesting PRIVATE $ { CMAKE_CURRENT_SOURCE_DIR })
                                                        add_dependencies(MaaHarmonyOSPipelineTesting MaaHarmonyOSFakeHdc) add_test(
                                                            NAME MaaHarmonyOSPipelineTesting COMMAND MaaHarmonyOSPipelineTesting
                                                                $<TARGET_FILE : MaaHarmonyOSFakeHdc> pipeline)
#The test runs 20 + sequential MaaTasker tasks and spawns fake_hdc.exe each
#time, so Windows Debug CI needs a wider budget than the 8 s single scenarios.
                                                            set_tests_properties(
                                                                MaaHarmonyOSPipelineTesting PROPERTIES
                                                                    TIMEOUT 60 RUN_SERIAL TRUE ENVIRONMENT
                                                                "MAA_FAKE_HDC_SCENARIO=pipeline;MAA_FAKE_HDC_ROOT=${CMAKE_CURRENT_BINARY_"
                                                                "DIR}/fake-hdc/pipeline")

                                                                set(fake_hdc_cases connect auto_single auto_empty auto_multiple offline connect_timeout
                                                                        monitor_exit find_device find_device_failure snapshot screencap
                                                                            fallback screencap_inline_success screencap_inline_corrupt_fallback_and_trip
                                                                                screencap_inline_transient_both_fail_no_trip screencap_slot_reuse_and_cleanup
                                                                                    screencap_slot_failure_no_stale_frame geometry_aspect_change geometry_runtime_resolution
                                                                                        geometry_smart_resolution geometry_transient_failure
                                                                                            geometry_stale_layout_transition geometry_orientation_flip
                                                                                                geometry_same_aspect_stale_transition
                                                                                                    geometry_runtime_smart_resolution_toggle geometry_persistent_failure
                                                                                                        geometry_late_physical_size
                                                                                                            recv_failure decode_failure
                                                                                                                disconnect_monitor_exit_fail_fast
                                                                                                                    framework_sequential_tasks
                                                                                                                        input unmapped_key activity
                                                                                                                            activity_failure activity_recovery
                                                                                                                                shell_errors shell_timeout
                                                                                                                                    missing_path
                                                                                                                                        path_with_spaces)

                                                                    foreach (case IN LISTS fake_hdc_cases) set(
                                                                        test_name MaaHarmonyOSFakeHdc_$ { case })
                                                                        set(test_root "${CMAKE_CURRENT_BINARY_DIR}/fake-hdc/${case}") add_test(
                                                                            NAME $ { test_name } COMMAND MaaHarmonyOSFakeTesting
                                                                                $<TARGET_FILE : MaaHarmonyOSFakeHdc> $ { case })
                                                                            set_tests_properties(
                                                                                $ { test_name } PROPERTIES TIMEOUT 8 ENVIRONMENT
                                                                                "MAA_FAKE_HDC_SCENARIO=${case};MAA_FAKE_HDC_ROOT=${test_"
                                                                                "root}") endforeach()

#Multi - child - process cases need a wider budget than the default 8 s on slow
#Windows Debug CI : the disconnect case connects twice and the geometry cases
#re - query dumpLayout across several frames.
                                                                                set_tests_properties(
                                                                                    MaaHarmonyOSFakeHdc_disconnect_monitor_exit_fail_fast
                                                                                        PROPERTIES TIMEOUT 30)
                                                                                    set_tests_properties(
                                                                                        MaaHarmonyOSFakeHdc_geometry_same_aspect_stale_transition
                                                                                            MaaHarmonyOSFakeHdc_geometry_runtime_smart_resolution_toggle
                                                                                                PROPERTIES TIMEOUT 15)

#The inline / slot cases capture several frames and (for the trip case) reconnect
#once, so the default 8 s budget is too tight on slow Windows Debug CI.
                                                                                        set_tests_properties(
                                                                                            MaaHarmonyOSFakeHdc_screencap_inline_success
                                                                                                MaaHarmonyOSFakeHdc_screencap_inline_corrupt_fallback_and_trip
                                                                                                    MaaHarmonyOSFakeHdc_screencap_inline_transient_both_fail_no_trip
                                                                                                        MaaHarmonyOSFakeHdc_screencap_slot_reuse_and_cleanup
                                                                                                            MaaHarmonyOSFakeHdc_screencap_slot_failure_no_stale_frame
                                                                                                                PROPERTIES TIMEOUT 20)

#A copied executable on Windows still needs the DLLs beside the original target.
                                                                                            set_tests_properties(
                                                                                                MaaHarmonyOSFakeHdc_path_with_spaces
                                                                                                    PROPERTIES ENVIRONMENT_MODIFICATION
                                                                                                "PATH=path_list_prepend:$<TARGET_FILE_DIR:"
                                                                                                "MaaHarmonyOSFakeHdc>")

                                                                                                set_target_properties(
                                                                                                    MaaHarmonyOSUnitTesting MaaHarmonyOSFactoryTesting
                                                                                                        MaaHarmonyOSPureTesting
                                                                                                            MaaHarmonyOSFakeHdc
                                                                                                                MaaHarmonyOSFakeTesting
                                                                                                                    MaaHarmonyOSToolkitTesting
                                                                                                                        MaaHarmonyOSPipelineTesting
                                                                                                                            PROPERTIES
                                                                                                                                FOLDER
                                                                                                                                    Testing)
