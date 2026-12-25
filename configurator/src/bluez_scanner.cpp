#include "bluez_scanner.hpp"
#include "hop/device/device_id.hpp"
#include "hop/systemd/bus_error.hpp"
#include "hop/systemd/managed_objects.hpp"
#include "hop/transport/ble/local_name.hpp"
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <set>
#include <string_view>
#include <vector>

namespace hop::configurator {
namespace {

using hop::systemd::BusError;
using hop::systemd::BusMessage;
using hop::transport::ble::LOCAL_NAME_PREFIX;

using namespace std::chrono_literals;

// sd-bus takes C strings. All views come from literals, so data() is null-terminated.
inline constexpr std::string_view BLUEZ                    = "org.bluez";
inline constexpr std::string_view ADAPTER_INTERFACE        = "org.bluez.Adapter1";
inline constexpr std::string_view DEVICE_INTERFACE         = "org.bluez.Device1";
inline constexpr std::string_view OBJECT_MANAGER_INTERFACE = "org.freedesktop.DBus.ObjectManager";

// How often the scanner asks BlueZ for its devices.
constexpr std::chrono::milliseconds POLL_INTERVAL = 500ms;

/** What one list of BlueZ objects holds for the scanner. */
struct BluezObjects {
    std::string adapter;                 ///< The first adapter, or empty if there is none.
    std::vector<std::string> device_ids; ///< The IDs of the HOP devices in range.
};

/**
 * Return the ID in a HOP device's name, such as 3F9A12C4 in HOP-3F9A12C4, or an empty string
 * for any other name.
 */
std::string device_id_of(std::string_view name) {
    if (!name.starts_with(LOCAL_NAME_PREFIX)) {
        return {};
    }

    const std::string_view id = name.substr(LOCAL_NAME_PREFIX.size());
    return hop::device::is_valid_id(id) ? std::string(id) : std::string();
}

/**
 * Read a device's properties, a{sv}, and return its ID if it is a HOP device in range. BlueZ
 * keeps devices it has seen before, but only one heard during this discovery has an RSSI.
 */
int read_device(sd_bus_message* properties, std::string& device_id) {
    std::string name;
    bool in_range = false;

    const int result = hop::systemd::read_properties(
        properties, [&](std::string_view property, sd_bus_message* value) {
            if (property == "RSSI") {
                in_range = true;
            }

            if (property != "Name") {
                return sd_bus_message_skip(value, "v");
            }

            const char* text = nullptr;
            const int read   = sd_bus_message_read(value, "v", "s", &text);
            if (read >= 0) {
                name = text;
            }

            return read;
        });

    if (result >= 0 && in_range) {
        device_id = device_id_of(name);
    }

    return result;
}

/** Ask BlueZ for its objects, and find the first adapter and the HOP devices in range. */
int list_objects(sd_bus* bus, BluezObjects& objects) {
    BusError error;
    BusMessage reply;
    const int result =
        sd_bus_call_method(bus, BLUEZ.data(), "/", OBJECT_MANAGER_INTERFACE.data(),
                           "GetManagedObjects", error.get(), reply.reset_and_get_address(), "");
    if (result < 0) {
        return result;
    }

    // By interface: a device is read for its ID, and the first adapter is remembered.
    return hop::systemd::read_managed_objects(
        reply.get(),
        [&objects](std::string_view path, std::string_view interface, sd_bus_message* properties) {
            if (interface == DEVICE_INTERFACE) {
                std::string device_id;
                const int read = read_device(properties, device_id);
                if (read >= 0 && !device_id.empty()) {
                    objects.device_ids.push_back(std::move(device_id));
                }

                return read;
            }

            if (interface == ADAPTER_INTERFACE && objects.adapter.empty()) {
                objects.adapter = path;
            }

            return sd_bus_message_skip(properties, "a{sv}");
        });
}

/** Call a method of the adapter that takes no arguments, such as StartDiscovery. */
int call_adapter(sd_bus* bus, const std::string& adapter, const char* method) {
    BusError error;
    return sd_bus_call_method(bus, BLUEZ.data(), adapter.c_str(), ADAPTER_INTERFACE.data(), method,
                              error.get(), nullptr, "");
}

/** Discover LE devices only, because HOP devices advertise over LE. */
int filter_le(sd_bus* bus, const std::string& adapter) {
    BusError error;
    return sd_bus_call_method(bus, BLUEZ.data(), adapter.c_str(), ADAPTER_INTERFACE.data(),
                              "SetDiscoveryFilter", error.get(), nullptr, "a{sv}", 1, "Transport",
                              "s", "le");
}

/** Wait for the interval, or less if a stop is requested first. */
void pause(std::chrono::milliseconds interval, const std::stop_token& stop) {
    std::mutex mutex;
    std::condition_variable_any woken;
    std::unique_lock lock(mutex);
    woken.wait_for(lock, stop, interval, [] { return false; });
}

} // namespace

std::unique_ptr<BluezScanner> BluezScanner::start(ScanHandlers handlers, int& error) {
    std::unique_ptr<BluezScanner> scanner(new BluezScanner(std::move(handlers)));
    error = sd_bus_open_system(scanner->m_own_bus.reset_and_get_address());
    if (error >= 0) {
        error = scanner->begin(scanner->m_own_bus.get());
    }

    return error < 0 ? nullptr : std::move(scanner);
}

std::unique_ptr<BluezScanner> BluezScanner::start(sd_bus* bus, ScanHandlers handlers, int& error) {
    std::unique_ptr<BluezScanner> scanner(new BluezScanner(std::move(handlers)));
    error = scanner->begin(bus);
    return error < 0 ? nullptr : std::move(scanner);
}

int BluezScanner::begin(sd_bus* bus) {
    m_bus = bus;

    BluezObjects objects;
    int result = list_objects(m_bus, objects);
    if (result < 0) {
        return result;
    }

    if (objects.adapter.empty()) {
        return -ENODEV;
    }

    m_adapter = objects.adapter;
    result    = filter_le(m_bus, m_adapter);
    if (result >= 0) {
        result = call_adapter(m_bus, m_adapter, "StartDiscovery");
    }

    if (result < 0) {
        return result;
    }

    // From here on only the thread uses the bus, because sd-bus is not thread-safe.
    m_thread = std::jthread([this](const std::stop_token& stop) { scan(stop); });
    return 0;
}

void BluezScanner::scan(const std::stop_token& stop) {
    std::set<std::string> reported;
    int error = 0;
    while (!stop.stop_requested()) {
        BluezObjects objects;
        error = list_objects(m_bus, objects);
        if (error < 0) {
            break;
        }

        for (const std::string& id : objects.device_ids) {
            const bool new_device = reported.insert(id).second;
            if (new_device) {
                m_handlers.on_found(id);
            }
        }

        pause(POLL_INTERVAL, stop);
    }

    // Closing the bus would stop discovery too, but only once the connection goes away.
    [[maybe_unused]]
    const int stopped = call_adapter(m_bus, m_adapter, "StopDiscovery");

    if (error < 0) {
        m_handlers.on_failure(error);
    }
}

} // namespace hop::configurator
