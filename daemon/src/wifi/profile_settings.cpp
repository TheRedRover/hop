#include "wifi/profile_settings.hpp"
#include "hop/detail/validation.hpp"
#include <array>
#include <string>
#include <uuid/uuid.h>

namespace hop::daemon::wifi {
namespace {

/** Map the security mode to NetworkManager's key management. */
const char* key_management(hop::wifi::PersonalSecurity security) {
    switch (security) {
        case hop::wifi::PersonalSecurity::Wpa2Wpa3:
            return "wpa-psk";
        case hop::wifi::PersonalSecurity::Wpa3Only:
            return "sae";
    }

    return "sae";
}

/** Close both nested containers, keeping the first error from the write. */
int close_pair(sd_bus_message* message, int result) {
    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }

    return result < 0 ? result : sd_bus_message_close_container(message);
}

/** Encode the SSID as raw bytes, preserving embedded zeroes. */
int append_ssid(sd_bus_message* message, const std::string& ssid) {
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result >= 0) {
        result = sd_bus_message_append(message, "s", "ssid");
    }

    if (result >= 0) {
        result = sd_bus_message_open_container(message, 'v', "ay");
    }

    if (result >= 0) {
        result = sd_bus_message_append_array(message, 'y', ssid.data(), ssid.size());
    }

    return close_pair(message, result);
}

/** Append the wireless settings group. */
int append_wireless(sd_bus_message* message, const std::string& ssid) {
    int result = sd_bus_message_open_container(message, 'e', "sa{sv}");
    if (result >= 0) {
        result = sd_bus_message_append(message, "s", "802-11-wireless");
    }

    if (result >= 0) {
        result = sd_bus_message_open_container(message, 'a', "{sv}");
    }

    if (result >= 0) {
        result = append_ssid(message, ssid);
    }

    if (result >= 0) {
        result = sd_bus_message_append(message, "{sv}", "mode", "s", "infrastructure");
    }

    return close_pair(message, result);
}

/**
 * Name the profile after the SSID when it is printable ASCII. A D-Bus string must be UTF-8
 * without zero bytes, but an SSID may hold any bytes, so any other SSID gets a name from the UUID.
 */
std::string profile_name(const std::string& ssid, const char* uuid_text) {
    if (hop::detail::is_printable_ascii(ssid)) {
        return ssid;
    }

    return std::string("HOP ") + uuid_text;
}

} // namespace

int append_profile_settings(sd_bus_message* message, const hop::wifi::WifiCredentials& credentials,
                            const ConnectionUuid& uuid) {
    int result = sd_bus_message_sensitive(message);
    if (result < 0) {
        return result;
    }

    std::array<char, 37> uuid_text{};
    uuid_unparse_lower(uuid.data(), uuid_text.data());
    const std::string name = profile_name(credentials.ssid, uuid_text.data());

    result = sd_bus_message_open_container(message, 'a', "{sa{sv}}");
    if (result < 0) {
        return result;
    }

    // Each call appends one group: its name, the number of settings, then key, type, value.
    result = sd_bus_message_append(message, "{sa{sv}}", "connection", 3, //
                                   "type", "s", "802-11-wireless",       //
                                   "uuid", "s", uuid_text.data(),        //
                                   "id", "s", name.c_str());
    if (result < 0) {
        return result;
    }

    result = append_wireless(message, credentials.ssid);
    if (result < 0) {
        return result;
    }

    const auto& auth = credentials.auth;
    result = sd_bus_message_append(message, "{sa{sv}}", "802-11-wireless-security", 2, //
                                   "key-mgmt", "s", key_management(auth.security),     //
                                   "psk", "s", auth.passphrase.c_str());
    if (result < 0) {
        return result;
    }

    result = sd_bus_message_append(message, "{sa{sv}}", "user", 1, //
                                   "data", "a{ss}", 1, OWNER_KEY.data(), OWNER_VALUE.data());
    if (result < 0) {
        return result;
    }

    // Require IPv4 configuration even when IPv6 succeeds first.
    result = sd_bus_message_append(message, "{sa{sv}}", "ipv4", 2, //
                                   "method", "s", "auto",          //
                                   "may-fail", "b", 0);
    if (result < 0) {
        return result;
    }

    return sd_bus_message_close_container(message);
}

} // namespace hop::daemon::wifi
