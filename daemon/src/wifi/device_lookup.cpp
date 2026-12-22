#include "wifi/device_lookup.hpp"
#include "hop/log/log.hpp"
#include "systemd/bus_error.hpp"
#include "systemd/handle.hpp"
#include <cerrno>
#include <cstdint>
#include <nm-dbus-interface.h>
#include <utility>
#include <vector>

namespace hop::daemon::wifi {
namespace {

using systemd::BusError;
using systemd::BusMessage;
using systemd::log_bus_error;

/** Ask NetworkManager for the object paths of all network devices. */
int list_devices(sd_bus* bus, std::vector<std::string>& paths) {
    BusError error;
    BusMessage reply;
    int result = sd_bus_call_method(bus, NM_DBUS_SERVICE, NM_DBUS_PATH, NM_DBUS_INTERFACE,
                                    "GetDevices", error.get(), reply.reset_and_get_address(), "");
    if (result < 0) {
        log_bus_error("Cannot list network devices: ", error.get());
        return result;
    }

    // The reply is an array of object paths, ao.
    result = sd_bus_message_enter_container(reply.get(), 'a', "o");
    if (result < 0) {
        return result;
    }

    const char* path = nullptr;
    while ((result = sd_bus_message_read(reply.get(), "o", &path)) > 0) {
        paths.emplace_back(path);
    }

    if (result < 0) {
        return result;
    }

    return sd_bus_message_exit_container(reply.get());
}

/** Read the NetworkManager device type, such as NM_DEVICE_TYPE_WIFI. */
int read_device_type(sd_bus* bus, const std::string& path, std::uint32_t& type) {
    BusError error;
    const int result =
        sd_bus_get_property_trivial(bus, NM_DBUS_SERVICE, path.c_str(), NM_DBUS_INTERFACE_DEVICE,
                                    "DeviceType", error.get(), 'u', &type);
    if (result < 0) {
        log_bus_error("Cannot read DeviceType for " + path + ": ", error.get());
    }

    return result;
}

} // namespace

int find_wifi_device(sd_bus* bus, std::string& device) {
    std::vector<std::string> paths;
    int result = list_devices(bus, paths);
    if (result < 0) {
        return result;
    }

    std::string found;
    for (const std::string& path : paths) {
        std::uint32_t type = 0;

        // Skipping an unreadable device could make two Wi-Fi adapters look like one.
        result = read_device_type(bus, path, type);
        if (result < 0) {
            return result;
        }

        if (type != NM_DEVICE_TYPE_WIFI) {
            continue;
        }

        if (!found.empty()) {
            log::message(LOG_ERR, "Cannot select a Wi-Fi device: there is more than one");
            return -ENOTUNIQ;
        }

        found = path;
    }

    if (found.empty()) {
        log::message(LOG_ERR, "Cannot find a Wi-Fi device");
        return -ENODEV;
    }

    log::message(LOG_DEBUG, "Wi-Fi device: ", found);
    device = std::move(found);
    return 0;
}

} // namespace hop::daemon::wifi
