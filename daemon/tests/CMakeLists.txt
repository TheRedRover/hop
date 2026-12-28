# The fake NetworkManager, shared with the end-to-end tests.
add_library(hop_daemon_test_support STATIC wifi/fake_network_manager.cpp)
target_include_directories(hop_daemon_test_support PUBLIC wifi)
target_link_libraries(hop_daemon_test_support PUBLIC hop_daemon)

add_executable(hop_daemon_tests
    startup_test.cpp
    ble/advertisement_test.cpp
    ble/connection_test.cpp
    ble/send_buffer_test.cpp
    provisioning/completion_flag_test.cpp
    provisioning/controller_test.cpp
    provisioning/state_machine_test.cpp
    wifi/device_lookup_test.cpp
    wifi/failure_reason_test.cpp
    wifi/network_manager_test.cpp
    wifi/profile_cleanup_test.cpp
    wifi/profile_settings_test.cpp
)
target_link_libraries(hop_daemon_tests PRIVATE hop_daemon hop_daemon_test_support
                                               hop_systemd_test_support GTest::gtest_main)

# The startup tests run the real hopd binary.
target_compile_definitions(hop_daemon_tests PRIVATE HOPD_PATH="$<TARGET_FILE:hopd>")
add_dependencies(hop_daemon_tests hopd)

gtest_discover_tests(hop_daemon_tests PROPERTIES LABELS daemon)

# Substitute Unix sockets only for this listener suite. Keep accept, epoll and close real.
add_executable(hop_listener_tests ble/listener_test.cpp)
target_link_libraries(hop_listener_tests PRIVATE hop_daemon GTest::gtest_main)
target_link_options(hop_listener_tests PRIVATE
    "LINKER:--wrap=socket,--wrap=bind,--wrap=setsockopt,--wrap=getsockopt")
gtest_discover_tests(hop_listener_tests PROPERTIES LABELS daemon)
