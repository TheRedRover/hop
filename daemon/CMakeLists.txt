add_library(hop_daemon STATIC
    src/provisioning/controller.cpp
    src/provisioning/state_machine.cpp
    src/systemd/bus_error.cpp
)
target_include_directories(hop_daemon PUBLIC src)
target_link_libraries(hop_daemon PUBLIC hop hop_log PkgConfig::Systemd)
