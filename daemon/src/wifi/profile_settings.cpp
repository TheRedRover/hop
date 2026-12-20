#include "wifi/profile_settings.hpp"
#include <array>
#include <uuid/uuid.h>

namespace hop::daemon::wifi {
namespace {

/** Open one setting group, such as "connection", as a{sv}. */
int open_group(sd_bus_message* message, const char* name) {
    int result = sd_bus_message_open_container(message, 'e', "sa{sv}");
    if (result >= 0) {
        result = sd_bus_message_append(message, "s", name);
    }

    if (result >= 0) {
        result = sd_bus_message_open_container(message, 'a', "{sv}");
    }

    return result;
}

/** Close a group opened by open_group(). */
int close_group(sd_bus_message* message) {
    const int result = sd_bus_message_close_container(message);
    if (result < 0) {
        return result;
    }

    return sd_bus_message_close_container(message);
}

/** Append the SSID as a byte array, the type NetworkManager expects. */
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

    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }

    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }

    return result;
}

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

} // namespace

int append_profile_settings(sd_bus_message* message, const hop::wifi::WifiCredentials& credentials,
                            const ConnectionUuid& uuid) {
    const auto& auth = std::get<hop::wifi::PersonalAuth>(credentials.auth);

    int result = sd_bus_message_sensitive(message);
    if (result < 0) {
        return result;
    }

    std::array<char, 37> uuid_text{};
    uuid_unparse_lower(uuid.data(), uuid_text.data());

    result = sd_bus_message_open_container(message, 'a', "{sa{sv}}");
    if (result < 0) {
        return result;
    }

    result = open_group(message, "connection");
    if (result >= 0) {
        result =
            sd_bus_message_append(message, "{sv}{sv}{sv}", "type", "s", "802-11-wireless", "uuid",
                                  "s", uuid_text.data(), "id", "s", credentials.ssid.c_str());
    }

    if (result >= 0) {
        result = close_group(message);
    }

    if (result >= 0) {
        result = open_group(message, "802-11-wireless");
    }

    if (result >= 0) {
        result = append_ssid(message, credentials.ssid);
    }

    if (result >= 0) {
        result = sd_bus_message_append(message, "{sv}", "mode", "s", "infrastructure");
    }

    if (result >= 0) {
        result = close_group(message);
    }

    if (result >= 0) {
        result = open_group(message, "802-11-wireless-security");
    }

    if (result >= 0) {
        result = sd_bus_message_append(message, "{sv}{sv}", "key-mgmt", "s",
                                       key_management(auth.security), "psk", "s",
                                       auth.passphrase.c_str());
    }

    if (result >= 0) {
        result = close_group(message);
    }

    // Activation succeeds only with an IPv4 address, so success means a usable network.
    if (result >= 0) {
        result = open_group(message, "ipv4");
    }

    if (result >= 0) {
        result =
            sd_bus_message_append(message, "{sv}{sv}", "method", "s", "auto", "may-fail", "b", 0);
    }

    if (result >= 0) {
        result = close_group(message);
    }

    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }

    return result;
}

} // namespace hop::daemon::wifi
