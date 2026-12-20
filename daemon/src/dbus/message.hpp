#ifndef HOP_DAEMON_SRC_DBUS_MESSAGE_HPP
#define HOP_DAEMON_SRC_DBUS_MESSAGE_HPP

#include <string>
#include <string_view>
#include <systemd/sd-bus.h>

namespace hop::daemon::dbus {

/**
 * Enter a dictionary a{...} whose entries have the given signature, such as "sv", and call
 * read_entry inside each entry. read_entry must read or skip the whole entry.
 *
 * @return The first negative value from sd-bus or read_entry, otherwise 0.
 */
template <typename ReadEntry>
int for_each_entry(sd_bus_message* message, std::string_view entry, ReadEntry&& read_entry) {
    const std::string entry_signature(entry);
    const std::string dictionary_signature = '{' + entry_signature + '}';

    int result = sd_bus_message_enter_container(message, 'a', dictionary_signature.c_str());
    if (result < 0) {
        return result;
    }

    while ((result = sd_bus_message_enter_container(message, 'e', entry_signature.c_str())) > 0) {
        result = read_entry();
        if (result < 0) {
            return result;
        }

        result = sd_bus_message_exit_container(message);
        if (result < 0) {
            return result;
        }
    }

    if (result < 0) {
        return result;
    }

    return sd_bus_message_exit_container(message);
}

} // namespace hop::daemon::dbus

#endif // HOP_DAEMON_SRC_DBUS_MESSAGE_HPP
