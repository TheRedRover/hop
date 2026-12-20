#ifndef HOP_DAEMON_SRC_WIFI_PROFILE_SETTINGS_HPP
#define HOP_DAEMON_SRC_WIFI_PROFILE_SETTINGS_HPP

#include "hop/wifi/credentials.hpp"
#include "wifi/connection_uuid.hpp"
#include <systemd/sd-bus.h>

namespace hop::daemon::wifi {

/**
 * Append NetworkManager settings (a{sa{sv}}) for a Wi-Fi profile that requires IPv4. The
 * message carries the passphrase, so it is marked sensitive and erased when freed.
 *
 * @return A negative errno-style value if the message cannot be built.
 */
[[nodiscard]]
int append_profile_settings(sd_bus_message* message, const hop::wifi::WifiCredentials& credentials,
                            const ConnectionUuid& uuid);

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_PROFILE_SETTINGS_HPP
