add_executable(hop_configurator_tests
    attempt_test.cpp
    channel_opener_test.cpp
    client_test.cpp
    inventory_test.cpp
    queue_test.cpp
    tls_transport_test.cpp
)
target_link_libraries(hop_configurator_tests PRIVATE hop_configurator GTest::gtest_main)

gtest_discover_tests(hop_configurator_tests PROPERTIES LABELS "lib;configurator")
