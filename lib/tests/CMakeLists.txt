add_executable(hop_lib_tests
    detail/validation_test.cpp
    device/device_id_test.cpp
    log/log_test.cpp
    provisioning/codes_test.cpp
    provisioning/messages_test.cpp
    security/wipe_test.cpp
    wifi/credentials_test.cpp
)
target_link_libraries(hop_lib_tests PRIVATE hop hop_log GTest::gtest_main)

gtest_discover_tests(hop_lib_tests PROPERTIES LABELS lib)
