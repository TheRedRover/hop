add_executable(hop_lib_tests
    device_id_test.cpp
    wifi_credentials_test.cpp
    setup_secret_test.cpp
    protocol_version_test.cpp
    provisioning/message_type_test.cpp
)
target_link_libraries(hop_lib_tests PRIVATE hop GTest::gtest_main)

gtest_discover_tests(hop_lib_tests PROPERTIES LABELS lib)
