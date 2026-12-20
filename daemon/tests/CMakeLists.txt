add_executable(hop_daemon_tests
    startup_test.cpp
    ble/connection_test.cpp
    ble/transport_test.cpp
    device/device_id_reader_test.cpp
    storage/file_store_test.cpp
    storage/state_codec_test.cpp
    provisioning/state_machine_test.cpp
    provisioning/controller_test.cpp
    provisioning/describe_test.cpp
    wifi/failure_reason_test.cpp
    wifi/network_manager_test.cpp
    wifi/profile_settings_test.cpp
)
target_compile_features(hop_daemon_tests PRIVATE cxx_std_20)
target_link_libraries(hop_daemon_tests PRIVATE hop_daemon hop_configurator_l2cap hop_test_support GTest::gtest_main
    GTest::gmock)
target_compile_definitions(hop_daemon_tests PRIVATE HOPD_PATH="$<TARGET_FILE:hopd>")
add_dependencies(hop_daemon_tests hopd)

gtest_discover_tests(hop_daemon_tests PROPERTIES LABELS daemon)
