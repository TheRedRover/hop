#include "wifi/connection_properties.hpp"
#include "dbus/message.hpp"
#include "wifi/nm_abi.hpp"
#include <cerrno>
#include <string_view>

namespace hop::daemon::wifi {

int read_connection_properties(sd_bus_message* reply, ConnectionProperties& values) {
    return dbus::for_each_entry(reply, "sv", [&] {
        const char* name = nullptr;
        const int read = sd_bus_message_read(reply, "s", &name);
        if (read <= 0) {
            return read < 0 ? read : -EBADMSG;
        }

        const std::string_view key(name);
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
            values.has_ipv4 = std::string_view(value) != "/";
        }
        return 0;
    });
}

} // namespace hop::daemon::wifi
