add_executable(hop_configurator_tests
    client_test.cpp
    l2cap_transport_test.cpp
    tls_transport_test.cpp
)
target_link_libraries(hop_configurator_tests PRIVATE hop_configurator_l2cap hop_test_support
    GTest::gtest_main)

gtest_discover_tests(hop_configurator_tests PROPERTIES LABELS configurator)
