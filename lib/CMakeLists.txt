include(zcbor.cmake)

add_library(hop STATIC
    src/provisioning/message_codec.cpp
    src/provisioning/reply_text.cpp
    src/security/pre_shared_key.cpp
    src/security/tls_session.cpp
    src/security/wipe.cpp
    src/transport/ble/address.cpp
    src/transport/ble/l2cap.cpp
    src/wifi/credentials.cpp
)
target_include_directories(hop PUBLIC include)
target_link_libraries(hop PRIVATE hop_cbor OpenSSL::SSL OpenSSL::Crypto)

# Logging stays out of hop so that the shared library needs no libsystemd.
add_library(hop_log STATIC src/log/log.cpp)
target_include_directories(hop_log PUBLIC include)
target_link_libraries(hop_log PRIVATE PkgConfig::Systemd)
