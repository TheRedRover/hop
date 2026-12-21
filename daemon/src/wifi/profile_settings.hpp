#ifndef HOP_DAEMON_SRC_WIFI_PROFILE_SETTINGS_HPP
#define HOP_DAEMON_SRC_WIFI_PROFILE_SETTINGS_HPP

#include "hop/wifi/credentials.hpp"
#include "wifi/connection_uuid.hpp"
#include <string_view>
#include <systemd/sd-bus.h>

namespace hop::daemon::wifi {

/**
 * User data that marks profiles created by hopd, so a restarted daemon can find its candidates.
 * Both views come from literals, so data() is null-terminated for sd-bus.
 */
inline constexpr std::string_view OWNER_KEY = "hop.owner";
inline constexpr std::string_view OWNER_VALUE = "hopd";

/**
 * Append NetworkManager settings (a{sa{sv}}) for a Wi-Fi profile that requires IPv4. The
 * message carries the passphrase, so it is marked sensitive and erased when freed.
 *
 * @return A negative errno-style value if the message cannot be built.
 */
[[nodiscard]]
int append_profile_settings(sd_bus_message* message, const hop::wifi::WifiCredentials& credentials,
                            const ConnectionUuid& uuid);

/**
 * Read NetworkManager settings (a{sa{sv}}), as GetSettings returns them, and check the owner mark.
 *
 * @return 1 if hopd created the profile, 0 if not, or a negative errno for a malformed message.
 */
[[nodiscard]]
int has_owner_mark(sd_bus_message* settings);

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_PROFILE_SETTINGS_HPP
