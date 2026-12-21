# Logs to the journal under systemd and to stderr otherwise.
add_library(hop_log STATIC src/log/log.cpp)
target_include_directories(hop_log PUBLIC include)
target_link_libraries(hop_log PRIVATE PkgConfig::Systemd)
