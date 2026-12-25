add_executable(hop_linux_configurator_tests
    bluez_channel_opener_test.cpp
    bluez_scanner_test.cpp
    device_table_test.cpp
    fake_bluez.cpp
    inventory_csv_test.cpp
    l2cap_transport_test.cpp
)
target_link_libraries(hop_linux_configurator_tests PRIVATE hop_linux_configurator GTest::gtest_main)

gtest_discover_tests(hop_linux_configurator_tests PROPERTIES LABELS configurator)
