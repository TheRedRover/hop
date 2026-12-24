add_executable(hop_daemon_tests
    startup_test.cpp
    ble/advertisement_test.cpp
    ble/connection_test.cpp
    provisioning/completion_flag_test.cpp
    provisioning/controller_test.cpp
    provisioning/state_machine_test.cpp
    systemd/bus_error_test.cpp
    systemd/handle_test.cpp
    wifi/device_lookup_test.cpp
    wifi/failure_reason_test.cpp
    wifi/fake_network_manager.cpp
    wifi/network_manager_test.cpp
    wifi/profile_cleanup_test.cpp
    wifi/profile_settings_test.cpp
)
target_link_libraries(hop_daemon_tests PRIVATE hop_daemon GTest::gtest_main)

# The startup tests run the real hopd binary.
target_compile_definitions(hop_daemon_tests PRIVATE HOPD_PATH="$<TARGET_FILE:hopd>")
add_dependencies(hop_daemon_tests hopd)

gtest_discover_tests(hop_daemon_tests PROPERTIES LABELS daemon)
