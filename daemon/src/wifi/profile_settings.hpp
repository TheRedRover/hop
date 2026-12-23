#ifndef HOP_DAEMON_SRC_WIFI_PROFILE_SETTINGS_HPP
#define HOP_DAEMON_SRC_WIFI_PROFILE_SETTINGS_HPP

#include "hop/wifi/credentials.hpp"
#include <string_view>
#include <systemd/sd-bus.h>
#include <systemd/sd-id128.h>

namespace hop::daemon::wifi {

// User data that marks profiles created by hopd, so a restarted daemon can find its leftovers.
// It lives in the data setting of the user group. All views come from literals, so data() is
// null-terminated for sd-bus.
inline constexpr std::string_view USER_GROUP    = "user";
inline constexpr std::string_view USER_DATA_KEY = "data";
inline constexpr std::string_view OWNER_KEY     = "hop.owner";
inline constexpr std::string_view OWNER_VALUE   = "hopd";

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

/**
 * Look for the hopd owner mark in profile settings, a{sa{sv}}, as GetSettings returns them.
 *
 * @param settings A received message positioned at the settings.
 * @param marked Set to true if the settings carry the mark, false otherwise.
 * @return 0, or a negative errno-style value for malformed settings.
 */
[[nodiscard]]
int read_owner_mark(sd_bus_message* settings, bool& marked);

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_PROFILE_SETTINGS_HPP
