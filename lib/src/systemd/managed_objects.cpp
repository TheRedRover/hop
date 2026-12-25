#include "hop/systemd/managed_objects.hpp"

namespace hop::systemd {

int read_managed_objects(sd_bus_message* reply, const InterfaceVisitor& visit) {
    int result = sd_bus_message_enter_container(reply, 'a', "{oa{sa{sv}}}");
    if (result < 0) {
        return result;
    }

    // By object:
    while ((result = sd_bus_message_enter_container(reply, 'e', "oa{sa{sv}}")) > 0) {
        const char* path = nullptr;
        result           = sd_bus_message_read(reply, "o", &path);
        if (result >= 0) {
            result = sd_bus_message_enter_container(reply, 'a', "{sa{sv}}");
        }

        if (result < 0) {
            return result;
        }

        // By interface:
        while ((result = sd_bus_message_enter_container(reply, 'e', "sa{sv}")) > 0) {
            const char* interface = nullptr;
            result                = sd_bus_message_read(reply, "s", &interface);
            if (result >= 0) {
                result = visit(path, interface, reply);
            }

            if (result >= 0) {
                result = sd_bus_message_exit_container(reply);
            }

            if (result < 0) {
                return result;
            }
        }

        if (result >= 0) {
            result = sd_bus_message_exit_container(reply);
        }

        if (result >= 0) {
            result = sd_bus_message_exit_container(reply);
        }

        if (result < 0) {
            return result;
        }
    }

    if (result >= 0) {
        result = sd_bus_message_exit_container(reply);
    }

    return result < 0 ? result : 0;
}

int read_properties(sd_bus_message* message, const PropertyVisitor& visit) {
    int result = sd_bus_message_enter_container(message, 'a', "{sv}");
    if (result < 0) {
        return result;
    }

    // By property:
    while ((result = sd_bus_message_enter_container(message, 'e', "sv")) > 0) {
        const char* name = nullptr;
        result           = sd_bus_message_read(message, "s", &name);
        if (result >= 0) {
            result = visit(name, message);
        }

        if (result >= 0) {
            result = sd_bus_message_exit_container(message);
        }

        if (result < 0) {
            return result;
        }
    }

    if (result >= 0) {
        result = sd_bus_message_exit_container(message);
    }

    return result < 0 ? result : 0;
}

} // namespace hop::systemd
