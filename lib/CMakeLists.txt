include(zcbor.cmake)

add_library(hop STATIC
    src/provisioning/message_codec.cpp
    src/provisioning/reply_text.cpp
    src/security/secret.cpp
    src/security/setup_secret.cpp
    src/security/tls_session.cpp
    src/transport/ble/address.cpp
    src/transport/ble/l2cap.cpp
    src/transport/ble/local_name.cpp
    src/wifi/credentials.cpp
)
target_include_directories(hop PUBLIC include)
target_compile_features(hop PUBLIC cxx_std_20)
target_link_libraries(hop PRIVATE hop_cbor OpenSSL::SSL OpenSSL::Crypto)

# Logging stays out of hop so that the protocol library needs no libsystemd.
add_library(hop_log STATIC src/log/log.cpp)
target_include_directories(hop_log PUBLIC include)
target_compile_features(hop_log PUBLIC cxx_std_20)
target_link_libraries(hop_log PRIVATE PkgConfig::Systemd)
