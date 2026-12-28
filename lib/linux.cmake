# Included by the Linux project after add_subdirectory(lib).
find_package(PkgConfig REQUIRED)
pkg_check_modules(Systemd REQUIRED IMPORTED_TARGET libsystemd)

add_library(hop_linux_ble STATIC lib/src/transport/ble/linux_l2cap.cpp)
target_link_libraries(hop_linux_ble PUBLIC hop)

# Logging stays out of hop so that the shared library needs no libsystemd.
add_library(hop_log STATIC lib/src/log/log.cpp)
target_include_directories(hop_log PUBLIC lib/include)
target_link_libraries(hop_log PRIVATE PkgConfig::Systemd)

# RAII and callback helpers for sd-bus and sd-event, shared by hopd and the Linux configurator.
add_library(hop_systemd STATIC
    lib/src/systemd/bus_error.cpp
    lib/src/systemd/managed_objects.cpp
    lib/src/systemd/object_paths.cpp
)
target_include_directories(hop_systemd PUBLIC lib/include)
target_link_libraries(hop_systemd PUBLIC PkgConfig::Systemd PRIVATE hop_log)
