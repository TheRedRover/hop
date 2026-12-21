cmake_minimum_required(VERSION 3.20)
project(hop LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(PkgConfig REQUIRED)
# 252 is the first release with sd_event_set_signal_exit().
pkg_check_modules(Systemd REQUIRED IMPORTED_TARGET libsystemd>=252)

pkg_check_modules(Uuid REQUIRED IMPORTED_TARGET uuid)

find_package(OpenSSL 3.0 REQUIRED)

add_subdirectory(lib)
add_subdirectory(configurator)

add_library(hop_daemon STATIC
    daemon/src/ble/advertisement.cpp
    daemon/src/ble/connection.cpp
    daemon/src/ble/listener.cpp
    daemon/src/ble/socket_watch.cpp
    daemon/src/dbus/message.cpp
    daemon/src/device/device_id_reader.cpp
    daemon/src/provisioning/completion_flag.cpp
    daemon/src/provisioning/controller.cpp
    daemon/src/provisioning/describe.cpp
    daemon/src/provisioning/state_machine.cpp
    daemon/src/wifi/device_lookup.cpp
    daemon/src/wifi/failure_reason.cpp
    daemon/src/wifi/network_manager.cpp
    daemon/src/wifi/profile_cleanup.cpp
    daemon/src/wifi/profile_settings.cpp
)
target_include_directories(hop_daemon PUBLIC daemon/src)
target_link_libraries(hop_daemon PUBLIC hop hop_log PkgConfig::Systemd PRIVATE PkgConfig::Uuid)

add_executable(hopd daemon/src/main.cpp)
target_compile_features(hopd PRIVATE cxx_std_20)
target_link_libraries(hopd PRIVATE hop_daemon PkgConfig::Systemd)

# Drives the Wi-Fi adapter on a real device; see scripts/pi-wifi-scenarios.sh.
add_executable(hop-wifi-check daemon/tools/wifi_check.cpp)
target_compile_features(hop-wifi-check PRIVATE cxx_std_20)
target_link_libraries(hop-wifi-check PRIVATE hop_daemon PkgConfig::Systemd PkgConfig::Uuid)

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    find_package(GTest CONFIG REQUIRED)
    include(GoogleTest)
    add_subdirectory(daemon/tests)
    add_subdirectory(lib/tests)
    add_subdirectory(configurator/tests)
    add_subdirectory(tests/integration)
endif()
