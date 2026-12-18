add_executable(hop_lib_tests
    device/device_id_test.cpp
    wifi/credentials_test.cpp
    security/setup_secret_test.cpp
    protocol/version_test.cpp
    transport/ble/local_name_test.cpp
    provisioning/message_type_test.cpp
    provisioning/attempt_id_test.cpp
)
target_link_libraries(hop_lib_tests PRIVATE hop GTest::gtest_main)

gtest_discover_tests(hop_lib_tests PROPERTIES LABELS lib)
