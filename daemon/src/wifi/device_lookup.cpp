#include "wifi/device_lookup.hpp"
#include "dbus/message.hpp"
#include "hop/log/log.hpp"
#include "wifi/nm_abi.hpp"
#include <cerrno>
#include <cstdint>
#include <utility>
#include <vector>

namespace hop::daemon::wifi {

using dbus::log_error;
using dbus::read_paths;
using nm::DEVICE_INTERFACE;
using nm::MANAGER_INTERFACE;
using nm::MANAGER_PATH;
using nm::SERVICE;

int find_wifi_device(sd_bus* bus, std::string& device) {
    dbus::Error list_error;
    dbus::Message reply;
    int result =
        sd_bus_call_method(bus, SERVICE.data(), MANAGER_PATH.data(), MANAGER_INTERFACE.data(),
                           "GetDevices", list_error.get(), reply.put(), "");
    if (result < 0) {
        log_error("Cannot list network devices: ", list_error.get());
        return result;
    }

    std::vector<std::string> paths;
    result = read_paths(reply.get(), paths);
    if (result < 0) {
        return result;
    }

    std::string found;
    for (const std::string& path : paths) {
        dbus::Error type_error;
        std::uint32_t type = 0;
        result =
            sd_bus_get_property_trivial(bus, SERVICE.data(), path.c_str(), DEVICE_INTERFACE.data(),
                                        "DeviceType", type_error.get(), 'u', &type);
        if (result < 0) {
            // Skipping an unknown device could make two Wi-Fi adapters look like one.
            log_error("Cannot read DeviceType for " + path + ": ", type_error.get());
            return result;
        }

        if (type != nm::NM_DEVICE_TYPE_WIFI) {
            continue;
        }

        if (!found.empty()) {
            log::message(LOG_ERR, "Cannot select a Wi-Fi device: multiple adapters found");
            return -ENOTUNIQ;
        }

        found = path;
    }

    if (found.empty()) {
        return -ENODEV;
    }

    log::message(LOG_DEBUG, "Wi-Fi device: ", found);
    device = std::move(found);
    return 0;
}

} // namespace hop::daemon::wifi
