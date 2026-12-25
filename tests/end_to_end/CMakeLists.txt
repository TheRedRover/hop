add_executable(hop_end_to_end_tests provisioning_test.cpp test_device.cpp)
target_link_libraries(hop_end_to_end_tests
    PRIVATE hop_daemon hop_daemon_test_support hop_linux_configurator GTest::gtest_main)

gtest_discover_tests(hop_end_to_end_tests PROPERTIES LABELS end-to-end)
