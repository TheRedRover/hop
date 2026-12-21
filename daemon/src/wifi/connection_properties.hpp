#ifndef HOP_DAEMON_SRC_WIFI_CONNECTION_PROPERTIES_HPP
#define HOP_DAEMON_SRC_WIFI_CONNECTION_PROPERTIES_HPP

#include <string>
#include <systemd/sd-bus.h>

namespace hop::daemon::wifi {

/** A snapshot of the active connection from NetworkManager's GetAll reply. */
struct ConnectionProperties {
    std::string profile;
    std::string uuid;
    std::string ipv4;
    bool activated = false;
};

/** Read the active connection identity and IPv4 configuration path. */
[[nodiscard]]
int read_connection_properties(sd_bus_message* reply, ConnectionProperties& values);

/** Read the wireless SSID from a profile's GetSettings reply. */
[[nodiscard]]
int read_profile_ssid(sd_bus_message* reply, std::string& ssid);

/** Read a variant containing one binary SSID, including any embedded zeroes. */
[[nodiscard]]
int read_ssid(sd_bus_message* reply, std::string& ssid);

/** Return one for a usable IPv4 address, zero for none, or a negative parse error. */
[[nodiscard]]
int has_ipv4_address(sd_bus_message* reply);

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_CONNECTION_PROPERTIES_HPP
