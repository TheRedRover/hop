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

# RAII and callback helpers for sd-bus and sd-event, shared by hopd and the Linux configurator.
add_library(hop_systemd STATIC
    src/systemd/bus_error.cpp
    src/systemd/managed_objects.cpp
    src/systemd/object_paths.cpp
)
target_include_directories(hop_systemd PUBLIC include)
target_link_libraries(hop_systemd PUBLIC PkgConfig::Systemd PRIVATE hop_log)

# The configurator's portable core talks to one device over any transport. hopd does not link it,
# and another platform reuses it with its own transport.
add_library(hop_configurator STATIC
    src/configurator/attempt.cpp
    src/configurator/channel_opener.cpp
    src/configurator/client.cpp
    src/configurator/inventory.cpp
    src/configurator/queue.cpp
    src/configurator/tls_transport.cpp
)
target_include_directories(hop_configurator PUBLIC include)
target_link_libraries(hop_configurator PUBLIC hop PRIVATE Threads::Threads)
