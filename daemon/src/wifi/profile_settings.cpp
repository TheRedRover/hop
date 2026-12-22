#include "wifi/profile_settings.hpp"
#include "hop/detail/validation.hpp"
#include <array>
#include <string>

namespace hop::daemon::wifi {
namespace {

using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

/** Map the security mode to NetworkManager's key management. */
const char* key_management(PersonalSecurity security) {
    switch (security) {
        case PersonalSecurity::Wpa2Wpa3:
            return "wpa-psk";
        case PersonalSecurity::Wpa3Only:
            return "sae";
    }

    return "sae";
}

/**
 * Name the profile after the SSID when it is printable text. A D-Bus string must be UTF-8
 * without zero bytes, but an SSID may hold any bytes, so any other SSID gets a name from the UUID.
 */
std::string profile_name(const std::string& ssid, const char* uuid_text) {
    if (hop::detail::is_printable_utf8(ssid)) {
        return ssid;
    }

    return std::string("HOP ") + uuid_text;
}

/** Append the SSID entry, {sv}, as raw bytes, so embedded zero bytes survive. */
int append_ssid(sd_bus_message* message, const std::string& ssid) {
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result < 0) {
        return result;
    }

    result = sd_bus_message_append(message, "s", "ssid");
    if (result < 0) {
        return result;
    }

    result = sd_bus_message_open_container(message, 'v', "ay");
    if (result < 0) {
        return result;
    }

    result = sd_bus_message_append_array(message, 'y', ssid.data(), ssid.size());
    if (result < 0) {
        return result;
    }

    result = sd_bus_message_close_container(message);
    if (result < 0) {
        return result;
    }

    return sd_bus_message_close_container(message);
}

/** Append the 802-11-wireless group. It has its own helper because the SSID is a byte array. */
int append_wireless(sd_bus_message* message, const std::string& ssid) {
    int result = sd_bus_message_open_container(message, 'e', "sa{sv}");
    if (result < 0) {
        return result;
    }

    result = sd_bus_message_append(message, "s", "802-11-wireless");
    if (result < 0) {
        return result;
    }

    result = sd_bus_message_open_container(message, 'a', "{sv}");
    if (result < 0) {
        return result;
    }

    result = append_ssid(message, ssid);
    if (result < 0) {
        return result;
    }

    result = sd_bus_message_append(message, "{sv}", "mode", "s", "infrastructure");
    if (result < 0) {
        return result;
    }

    result = sd_bus_message_close_container(message);
    if (result < 0) {
        return result;
    }

    return sd_bus_message_close_container(message);
}

} // namespace

int append_profile_settings(sd_bus_message* message, const WifiCredentials& credentials,
                            sd_id128_t uuid) {
    int result = sd_bus_message_sensitive(message);
    if (result < 0) {
        return result;
    }

    std::array<char, SD_ID128_UUID_STRING_MAX> uuid_text{};
    sd_id128_to_uuid_string(uuid, uuid_text.data());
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

    result = sd_bus_message_append(message, "{sa{sv}}", "802-11-wireless-security", 2,    //
                                   "key-mgmt", "s", key_management(credentials.security), //
                                   "psk", "s", credentials.passphrase.c_str());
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
