#include "wifi/connection_properties.hpp"
#include "dbus/message.hpp"
#include "hop/wifi/credentials.hpp"
#include "wifi/nm_abi.hpp"
#include <arpa/inet.h>
#include <cerrno>
#include <string_view>

namespace hop::daemon::wifi {
namespace {

/** Read each property name and let the visitor consume its variant. */
template <typename Visitor> int read_properties(sd_bus_message* reply, Visitor visit) {
    return dbus::for_each_entry(reply, "sv", [&] {
        const char* key = nullptr;
        const int result = sd_bus_message_read(reply, "s", &key);
        if (result <= 0) {
            return result < 0 ? result : -EBADMSG;
        }

        return visit(std::string_view(key));
    });
}

/** Exclude unspecified, loopback, link-local, multicast and reserved addresses. */
bool usable_ipv4(const char* text) {
    in_addr address{};
    if (inet_pton(AF_INET, text, &address) != 1) {
        return false;
    }

    const auto host = ntohl(address.s_addr);
    const auto first = host >> 24;
    return first != 0 && first != 127 && first < 224 && (host >> 16) != 0xa9fe;
}

/** Read one address dictionary, ignoring attributes such as prefix and label. */
int read_address(sd_bus_message* reply, bool& usable) {
    return read_properties(reply, [&](std::string_view key) {
        if (key != "address") {
            return sd_bus_message_skip(reply, "v");
        }

        const char* text = nullptr;
        const int result = sd_bus_message_read(reply, "v", "s", &text);
        if (result <= 0) {
            return result < 0 ? result : -EBADMSG;
        }

        usable |= usable_ipv4(text);
        return 0;
    });
}

} // namespace

int read_connection_properties(sd_bus_message* reply, ConnectionProperties& values) {
    return read_properties(reply, [&](std::string_view key) {
        if (key == "State") {
            std::uint32_t state = 0;
            const int result = sd_bus_message_read(reply, "v", "u", &state);
            values.activated = state == nm::NM_ACTIVE_CONNECTION_STATE_ACTIVATED;
            return result;
        }

        if (key != "Connection" && key != "Uuid" && key != "Ip4Config") {
            return sd_bus_message_skip(reply, "v");
        }

        const char* value = nullptr;
        const int result = sd_bus_message_read(reply, "v", key == "Uuid" ? "s" : "o", &value);
        if (result <= 0) {
            return result < 0 ? result : -EBADMSG;
        }

        if (key == "Connection") {
            values.profile = value;
        } else if (key == "Uuid") {
            values.uuid = value;
        } else {
            values.ipv4 = value;
        }
        return 0;
    });
}

int read_ssid(sd_bus_message* reply, std::string& ssid) {
    int result = sd_bus_message_enter_container(reply, 'v', "ay");
    if (result <= 0) {
        return result < 0 ? result : -EBADMSG;
    }

    const void* bytes = nullptr;
    std::size_t size = 0;
    result = sd_bus_message_read_array(reply, 'y', &bytes, &size);
    if (result <= 0 || size == 0 || size > hop::wifi::SSID_MAX_LENGTH) {
        return result < 0 ? result : -EBADMSG;
    }

    ssid.assign(static_cast<const char*>(bytes), size);
    return sd_bus_message_exit_container(reply);
}

int read_profile_ssid(sd_bus_message* reply, std::string& ssid) {
    return dbus::for_each_entry(reply, "sa{sv}", [&] {
        const char* group = nullptr;
        const int result = sd_bus_message_read(reply, "s", &group);
        if (result <= 0) {
            return result < 0 ? result : -EBADMSG;
        }

        if (std::string_view(group) != "802-11-wireless") {
            return sd_bus_message_skip(reply, "a{sv}");
        }

        return read_properties(reply, [&](std::string_view key) {
            return key == "ssid" ? read_ssid(reply, ssid) : sd_bus_message_skip(reply, "v");
        });
    });
}

int has_ipv4_address(sd_bus_message* reply) {
    int result = sd_bus_message_enter_container(reply, 'v', "aa{sv}");
    if (result > 0) {
        result = sd_bus_message_enter_container(reply, 'a', "a{sv}");
    }

    if (result <= 0) {
        return result < 0 ? result : -EBADMSG;
    }

    bool usable = false;
    while ((result = sd_bus_message_at_end(reply, 0)) == 0) {
        result = read_address(reply, usable);
        if (result < 0) {
            return result;
        }
    }

    return result < 0 ? result : static_cast<int>(usable);
}

} // namespace hop::daemon::wifi
