#include "wifi/profile_cleanup.hpp"
#include "dbus/message.hpp"
#include "hop/log/log.hpp"
#include "wifi/nm_abi.hpp"
#include "wifi/profile_settings.hpp"
#include <cerrno>
#include <string_view>
#include <vector>

namespace hop::daemon::wifi {
namespace {

using dbus::log_error;
using dbus::read_paths;
using nm::PROFILE_INTERFACE;
using nm::SERVICE;
using nm::SETTINGS_INTERFACE;
using nm::SETTINGS_PATH;

/** Read the variant that holds user data, a{ss}, and look for the owner mark in it. */
int read_user_data(sd_bus_message* message, bool& marked) {
    int result = sd_bus_message_enter_container(message, 'v', "a{ss}");
    if (result < 0) {
        return result;
    }

    result = dbus::for_each_entry(message, "ss", [&] {
        const char* name = nullptr;
        const char* value = nullptr;
        const int read = sd_bus_message_read(message, "ss", &name, &value);
        if (read <= 0) {
            return read < 0 ? read : -EBADMSG;
        }

        marked = marked || (name == OWNER_KEY && value == OWNER_VALUE);
        return 0;
    });
    if (result < 0) {
        return result;
    }

    return sd_bus_message_exit_container(message);
}

/**
 * Read NetworkManager settings (a{sa{sv}}), as GetSettings returns them, and check the owner mark.
 *
 * @return 1 if hopd created the profile, 0 if not, or a negative errno for a malformed message.
 */
int has_owner_mark(sd_bus_message* settings) {
    bool marked = false;
    const int result = dbus::for_each_entry(settings, "sa{sv}", [&] {
        const char* group = nullptr;
        int read = sd_bus_message_read(settings, "s", &group);
        if (read <= 0) {
            return read < 0 ? read : -EBADMSG;
        }

        if (std::string_view(group) != "user") {
            return sd_bus_message_skip(settings, "a{sv}");
        }

        return dbus::for_each_entry(settings, "sv", [&] {
            const char* key = nullptr;
            read = sd_bus_message_read(settings, "s", &key);
            if (read <= 0) {
                return read < 0 ? read : -EBADMSG;
            }

            if (std::string_view(key) != "data") {
                return sd_bus_message_skip(settings, "v");
            }

            return read_user_data(settings, marked);
        });
    });

    if (result < 0) {
        return result;
    }

    return marked ? 1 : 0;
}

/** Return true for an in-memory profile with the hopd owner mark. Log and skip on errors. */
bool is_stale_candidate(sd_bus* bus, const std::string& path) {
    dbus::Error unsaved_error;
    int unsaved = 0;
    int result =
        sd_bus_get_property_trivial(bus, SERVICE.data(), path.c_str(), PROFILE_INTERFACE.data(),
                                    "Unsaved", unsaved_error.get(), 'b', &unsaved);
    if (result < 0) {
        log_error("Cannot check whether a Wi-Fi profile is saved: ", unsaved_error.get());
        return false;
    }

    if (!unsaved) {
        return false;
    }

    dbus::Error settings_error;
    dbus::Message reply;
    result = sd_bus_call_method(bus, SERVICE.data(), path.c_str(), PROFILE_INTERFACE.data(),
                                "GetSettings", settings_error.get(), reply.put(), "");
    if (result < 0) {
        log_error("Cannot read Wi-Fi profile settings: ", settings_error.get());
        return false;
    }

    result = has_owner_mark(reply.get());
    if (result < 0) {
        log::failure("Cannot read Wi-Fi profile settings: ", result);
        return false;
    }

    return result > 0;
}

} // namespace

int delete_stale_candidates(sd_bus* bus) {
    dbus::Error list_error;
    dbus::Message reply;
    int result =
        sd_bus_call_method(bus, SERVICE.data(), SETTINGS_PATH.data(), SETTINGS_INTERFACE.data(),
                           "ListConnections", list_error.get(), reply.put(), "");
    if (result < 0) {
        log_error("Cannot list Wi-Fi profiles: ", list_error.get());
        return result;
    }

    std::vector<std::string> paths;
    result = read_paths(reply.get(), paths);
    if (result < 0) {
        return result;
    }

    for (const std::string& path : paths) {
        if (!is_stale_candidate(bus, path)) {
            continue;
        }

        dbus::Error delete_error;
        result = sd_bus_call_method(bus, SERVICE.data(), path.c_str(), PROFILE_INTERFACE.data(),
                                    "Delete", delete_error.get(), nullptr, "");
        if (result < 0) {
            log_error("Cannot delete a stale Wi-Fi candidate: ", delete_error.get());
            continue;
        }

        log::message(LOG_NOTICE, "Deleted a Wi-Fi candidate left by an earlier run: ", path);
    }

    return 0;
}

} // namespace hop::daemon::wifi
