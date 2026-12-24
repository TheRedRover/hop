add_library(hop_daemon STATIC
    src/ble/advertisement.cpp
    src/ble/connection.cpp
    src/ble/listener.cpp
    src/ble/socket_watch.cpp
    src/provisioning/completion_flag.cpp
    src/provisioning/controller.cpp
    src/provisioning/state_machine.cpp
    src/systemd/bus_error.cpp
    src/systemd/object_paths.cpp
    src/wifi/device_lookup.cpp
    src/wifi/failure_reason.cpp
    src/wifi/network_manager.cpp
    src/wifi/profile_cleanup.cpp
    src/wifi/profile_settings.cpp
)
target_include_directories(hop_daemon PUBLIC src)

# NetworkManager's D-Bus constants come from libnm-dev. hopd needs only this header, which
# has no dependencies, so it neither links libnm nor pulls in GLib.
find_path(NM_DBUS_INTERFACE_DIR nm-dbus-interface.h PATH_SUFFIXES libnm REQUIRED)
target_include_directories(hop_daemon SYSTEM PUBLIC ${NM_DBUS_INTERFACE_DIR})
target_link_libraries(hop_daemon PUBLIC hop hop_log PkgConfig::Systemd)

add_executable(hopd src/main.cpp)
target_link_libraries(hopd PRIVATE hop_daemon)

include(GNUInstallDirs)
configure_file(hopd.service.in hopd.service @ONLY)
install(TARGETS hopd)
# systemd reads units under the default /usr/local prefix too.
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/hopd.service DESTINATION lib/systemd/system)
