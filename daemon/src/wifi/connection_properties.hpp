#ifndef HOP_DAEMON_SRC_WIFI_CONNECTION_PROPERTIES_HPP
#define HOP_DAEMON_SRC_WIFI_CONNECTION_PROPERTIES_HPP

#include <string>
#include <systemd/sd-bus.h>

namespace hop::daemon::wifi {

/** A snapshot of the active connection from NetworkManager's GetAll reply. */
struct ConnectionProperties {
    std::string profile;
    std::string uuid;
    bool has_ipv4 = false;
    bool activated = false;
};

/** Read the active profile identity, activation state and presence of IPv4 configuration. */
[[nodiscard]]
int read_connection_properties(sd_bus_message* reply, ConnectionProperties& values);

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_CONNECTION_PROPERTIES_HPP
