# Helpers for tests that build D-Bus messages, shared with the daemon tests.
add_library(hop_systemd_test_support INTERFACE)
target_include_directories(hop_systemd_test_support INTERFACE support)
target_link_libraries(hop_systemd_test_support INTERFACE hop_systemd GTest::gtest)

add_executable(hop_lib_tests
    detail/validation_test.cpp
    device/device_id_test.cpp
    log/log_test.cpp
    provisioning/codes_test.cpp
    provisioning/message_codec_test.cpp
    provisioning/messages_test.cpp
    provisioning/reply_text_test.cpp
    security/pre_shared_key_test.cpp
    security/tls_session_test.cpp
    security/wipe_test.cpp
    systemd/bus_error_test.cpp
    systemd/handle_test.cpp
    systemd/managed_objects_test.cpp
    transport/ble/address_test.cpp
    transport/ble/kernel_abi_test.cpp
    transport/ble/l2cap_test.cpp
    transport/ble/local_name_test.cpp
    wifi/credentials_test.cpp
)
target_link_libraries(hop_lib_tests PRIVATE hop hop_linux_ble hop_log hop_systemd hop_systemd_test_support
                                            OpenSSL::SSL OpenSSL::Crypto GTest::gtest_main)

gtest_discover_tests(hop_lib_tests PROPERTIES LABELS lib)

add_test(NAME Protocol.MessageSchema
    COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/protocol/messages_test.py
            ${PROJECT_SOURCE_DIR}/lib/protocol/messages.cddl)
set_tests_properties(Protocol.MessageSchema PROPERTIES LABELS "lib;protocol")

add_subdirectory(configurator)

# Keep the socket option fake out of the tests that use real sockets.
add_executable(hop_mtu_tests transport/ble/mtu_test.cpp)
target_link_libraries(hop_mtu_tests PRIVATE hop_linux_ble GTest::gtest_main)
target_link_options(hop_mtu_tests PRIVATE "LINKER:--wrap=getsockopt")
gtest_discover_tests(hop_mtu_tests PROPERTIES LABELS lib)
