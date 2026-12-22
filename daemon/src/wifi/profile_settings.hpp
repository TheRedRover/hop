#ifndef HOP_DAEMON_SRC_WIFI_PROFILE_SETTINGS_HPP
#define HOP_DAEMON_SRC_WIFI_PROFILE_SETTINGS_HPP

#include "hop/wifi/credentials.hpp"
#include <string_view>
#include <systemd/sd-bus.h>
#include <systemd/sd-id128.h>

namespace hop::daemon::wifi {

// User data that marks profiles created by hopd, so a restarted daemon can find its leftovers.
// Both views come from literals, so data() is null-terminated for sd-bus.
inline constexpr std::string_view OWNER_KEY   = "hop.owner";
inline constexpr std::string_view OWNER_VALUE = "hopd";

/**
 * Append the NetworkManager settings, a{sa{sv}}, of a Wi-Fi profile that requires IPv4.
 * The message carries the passphrase, so it is marked sensitive and wiped when freed.
 *
 * @param message An open method call to append to.
 * @param credentials The network to join.
 * @param uuid The profile's UUID, which also names it if the SSID is not printable text.
 * @return 0, or a negative errno-style value if the message cannot be built.
 */
[[nodiscard]]
int append_profile_settings(sd_bus_message* message, const hop::wifi::WifiCredentials& credentials,
                            sd_id128_t uuid);

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_PROFILE_SETTINGS_HPP
