#include "wifi/profile_cleanup.hpp"
#include "hop/log/log.hpp"
#include "hop/systemd/bus_error.hpp"
#include "hop/systemd/handle.hpp"
#include "hop/systemd/object_paths.hpp"
#include "wifi/profile_settings.hpp"
#include <cstdint>
#include <nm-dbus-interface.h>
#include <string>
#include <vector>

namespace hop::daemon::wifi {
namespace {

using systemd::BusError;
using systemd::BusMessage;
using systemd::log_bus_error;
using systemd::read_object_paths;

/** Return true for an unsaved profile with the hopd owner mark. Log and skip on errors. */
bool is_stale(sd_bus* bus, const std::string& path) {
    // Check Flags first: it is cheap, and most profiles are saved.
    BusError flags_error;
    std::uint32_t flags = 0;
    int result          = sd_bus_get_property_trivial(bus, NM_DBUS_SERVICE, path.c_str(),
                                                      NM_DBUS_INTERFACE_SETTINGS_CONNECTION, "Flags",
                                                      flags_error.get(), 'u', &flags);
    if (result < 0) {
        log_bus_error("Cannot read the flags of Wi-Fi profile " + path + ": ", flags_error.get());
        return false;
    }

    if ((flags & NM_SETTINGS_CONNECTION_FLAG_UNSAVED) == 0) {
        return false;
    }

    // GetSettings leaves out secrets, so no passphrase passes through here.
    BusError settings_error;
    BusMessage reply;
    result = sd_bus_call_method(bus, NM_DBUS_SERVICE, path.c_str(),
                                NM_DBUS_INTERFACE_SETTINGS_CONNECTION, "GetSettings",
                                settings_error.get(), reply.reset_and_get_address(), "");
    if (result < 0) {
        log_bus_error("Cannot read Wi-Fi profile " + path + ": ", settings_error.get());
        return false;
    }

    bool marked = false;
    result      = read_owner_mark(reply.get(), marked);
    if (result < 0) {
        log::failure("Cannot read Wi-Fi profile " + path + ": ", result);
        return false;
    }

    return marked;
}

} // namespace

int delete_stale_profiles(sd_bus* bus) {
    BusError list_error;
    BusMessage reply;
    int result =
        sd_bus_call_method(bus, NM_DBUS_SERVICE, NM_DBUS_PATH_SETTINGS, NM_DBUS_INTERFACE_SETTINGS,
                           "ListConnections", list_error.get(), reply.reset_and_get_address(), "");
    if (result < 0) {
        log_bus_error("Cannot list Wi-Fi profiles: ", list_error.get());
        return result;
    }

    std::vector<std::string> paths;
    result = read_object_paths(reply.get(), paths);
    if (result < 0) {
        log::failure("Cannot read the list of Wi-Fi profiles: ", result);
        return result;
    }

    for (const std::string& path : paths) {
        if (!is_stale(bus, path)) {
            continue;
        }

        BusError delete_error;
        result = sd_bus_call_method(bus, NM_DBUS_SERVICE, path.c_str(),
                                    NM_DBUS_INTERFACE_SETTINGS_CONNECTION, "Delete",
                                    delete_error.get(), nullptr, "");
        if (result < 0) {
            log_bus_error("Cannot delete stale Wi-Fi profile " + path + ": ", delete_error.get());
            continue;
        }

        log::message(LOG_NOTICE, "Deleted a Wi-Fi profile left by an earlier run: ", path);
    }

    return 0;
}

} // namespace hop::daemon::wifi
