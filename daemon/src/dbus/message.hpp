#ifndef HOP_DAEMON_SRC_DBUS_MESSAGE_HPP
#define HOP_DAEMON_SRC_DBUS_MESSAGE_HPP

#include "handle.hpp"
#include <string>
#include <string_view>
#include <systemd/sd-bus.h>
#include <vector>

namespace hop::daemon::dbus {

/** A reference to a method call or reply. Releasing the last one wipes a sensitive message. */
using Message = Handle<sd_bus_message, sd_bus_message_unref>;

/**
 * Own the error that a blocking sd-bus call fills in and free it on scope exit.
 * sd-bus requires an unset error for every call, so use a fresh one per call.
 */
class Error {
  public:
    Error() = default;
    Error(const Error&) = delete;
    Error& operator=(const Error&) = delete;

    /** Free the name and message that a failed call stored. */
    ~Error() {
        sd_bus_error_free(&m_error);
    }

    /** Return the error for a blocking call to fill in or for log_error() to read. */
    [[nodiscard]]
    sd_bus_error* get() noexcept {
        return &m_error;
    }

  private:
    sd_bus_error m_error = SD_BUS_ERROR_NULL;
};

// Standard D-Bus interfaces. The views come from literals, so data() is null-terminated.
inline constexpr std::string_view PROPERTIES_INTERFACE = "org.freedesktop.DBus.Properties";
inline constexpr std::string_view OBJECT_MANAGER_INTERFACE = "org.freedesktop.DBus.ObjectManager";

/** Return the error message, or the error name if the peer sent no message. */
[[nodiscard]]
std::string_view error_text(const sd_bus_error* error);

/** Log a failed D-Bus call with error_text(). */
void log_error(std::string_view operation, const sd_bus_error* error);

/**
 * Read an array of object paths, ao, and append them to paths.
 * @return 0, or a negative errno-style value for a malformed message.
 */
[[nodiscard]]
int read_paths(sd_bus_message* message, std::vector<std::string>& paths);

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
