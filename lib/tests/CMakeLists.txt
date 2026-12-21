# Helpers that the libhop, configurator and daemon tests share.
add_library(hop_test_support INTERFACE)
target_include_directories(hop_test_support INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(hop_test_support INTERFACE hop)

add_executable(hop_lib_tests
    device/device_id_test.cpp
    wifi/credentials_test.cpp
    security/secret_test.cpp
    security/setup_secret_test.cpp
    security/tls_session_test.cpp
    transport/ble/address_test.cpp
    transport/ble/local_name_test.cpp
    provisioning/code_names_test.cpp
    provisioning/attempt_id_test.cpp
    provisioning/message_codec_test.cpp
    provisioning/reply_text_test.cpp
    log/log_test.cpp
)
target_link_libraries(hop_lib_tests
    PRIVATE hop hop_cbor hop_log hop_test_support OpenSSL::SSL OpenSSL::Crypto
            GTest::gtest_main)

gtest_discover_tests(hop_lib_tests PROPERTIES LABELS lib)

add_test(NAME Protocol.MessageSchema
    COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/protocol/messages_test.py
            ${PROJECT_SOURCE_DIR}/docs/protocol/messages.cddl)
set_tests_properties(Protocol.MessageSchema PROPERTIES LABELS "lib;protocol")
