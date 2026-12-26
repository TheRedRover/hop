#include "bluez_scanner.hpp"
#include "hop/device/device_id.hpp"
#include "hop/systemd/bus_error.hpp"
#include "hop/systemd/managed_objects.hpp"
#include "hop/transport/ble/local_name.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

namespace hop::configurator {
namespace {

using hop::systemd::BusError;
using hop::systemd::BusMessage;
using hop::transport::ble::Address;
using hop::transport::ble::LOCAL_NAME_PREFIX;

using namespace std::chrono_literals;

// sd-bus takes C strings. All views come from literals, so data() is null-terminated.
inline constexpr std::string_view BLUEZ                    = "org.bluez";
inline constexpr std::string_view ADAPTER_INTERFACE        = "org.bluez.Adapter1";
inline constexpr std::string_view DEVICE_INTERFACE         = "org.bluez.Device1";
inline constexpr std::string_view OBJECT_MANAGER_INTERFACE = "org.freedesktop.DBus.ObjectManager";

// How often the scanner asks BlueZ for its devices.
constexpr std::chrono::milliseconds POLL_INTERVAL = 500ms;

// The longest wait for BlueZ to drop a link. It answers once the link is gone.
constexpr std::uint64_t DISCONNECT_TIMEOUT_USEC = 5'000'000;

/** A HOP device in range. */
struct ScannedDevice {
    std::string id;   ///< The ID in its advertised name.
    Address address;  ///< Its public address, which a channel connects to.
    std::string path; ///< Its BlueZ object.
};

/** What one list of BlueZ objects holds for the scanner. */
struct BluezObjects {
    std::string adapter;                ///< The first adapter, or empty if there is none.
    std::vector<ScannedDevice> devices; ///< The HOP devices in range.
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
 * Read a device's properties, a{sv}, and keep the device if it is a HOP device in range.
 *
 * BlueZ keeps devices it has seen before, but only one heard during this discovery has an RSSI.
 * hopd advertises from its public address, and the L2CAP transport connects to public addresses
 * only, so a device behind a random address is left out too.
 */
int read_device(sd_bus_message* properties, std::optional<ScannedDevice>& device) {
    std::string name;
    std::string address;
    std::string address_type;
    bool in_range = false;

    const int result = hop::systemd::read_properties(
        properties, [&](std::string_view property, sd_bus_message* value) {
            std::string* text = nullptr;
            if (property == "Name") {
                text = &name;
            } else if (property == "Address") {
                text = &address;
            } else if (property == "AddressType") {
                text = &address_type;
            } else if (property == "RSSI") {
                in_range = true;
            }

            if (text == nullptr) {
                return sd_bus_message_skip(value, "v");
            }

            const char* read_text = nullptr;
            const int read        = sd_bus_message_read(value, "v", "s", &read_text);
            if (read >= 0) {
                *text = read_text;
            }

            return read;
        });

    if (result < 0 || !in_range || address_type != "public") {
        return result;
    }

    std::string id                      = device_id_of(name);
    const std::optional<Address> parsed = hop::transport::ble::parse_address(address);
    if (!id.empty() && parsed.has_value()) {
        device = ScannedDevice{.id = std::move(id), .address = *parsed, .path = {}};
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
                std::optional<ScannedDevice> device;
                const int read = read_device(properties, device);
                if (read >= 0 && device.has_value()) {
                    device->path = path;
                    objects.devices.push_back(std::move(*device));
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

    // From here on the thread and disconnect() share the bus, one at a time.
    m_thread = std::jthread([this](const std::stop_token& stop) { scan(stop); });
    return 0;
}

std::optional<Address> BluezScanner::address_of(const std::string& device_id) const {
    const std::lock_guard lock(m_mutex);
    const auto found = m_devices.find(device_id);
    if (found == m_devices.end()) {
        return std::nullopt;
    }

    return found->second.address;
}

int BluezScanner::disconnect(const std::string& device_id) {
    std::string path;
    {
        const std::lock_guard lock(m_mutex);
        const auto found = m_devices.find(device_id);
        if (found == m_devices.end()) {
            return -EHOSTDOWN;
        }

        path = found->second.path;
    }

    const std::lock_guard bus_lock(m_bus_mutex);
    BusMessage call;
    int result =
        sd_bus_message_new_method_call(m_bus, call.reset_and_get_address(), BLUEZ.data(),
                                       path.c_str(), DEVICE_INTERFACE.data(), "Disconnect");
    if (result < 0) {
        return result;
    }

    BusError error;
    result = sd_bus_call(m_bus, call.get(), DISCONNECT_TIMEOUT_USEC, error.get(), nullptr);
    return result < 0 ? result : 0;
}

void BluezScanner::remember(const std::string& device_id, KnownDevice device) {
    const std::lock_guard lock(m_mutex);
    m_devices.insert_or_assign(device_id, std::move(device));
}

void BluezScanner::scan(const std::stop_token& stop) {
    // The devices reported last, so the handler hears only of changes.
    std::vector<std::string> reported;

    int error = 0;
    while (!stop.stop_requested()) {
        BluezObjects objects;
        {
            const std::lock_guard bus_lock(m_bus_mutex);
            error = list_objects(m_bus, objects);
        }

        if (error < 0) {
            break;
        }

        std::vector<std::string> nearby;
        for (ScannedDevice& device : objects.devices) {
            nearby.push_back(device.id);
            remember(device.id, {.address = device.address, .path = std::move(device.path)});
        }

        // Sorted and without duplicates, so the same devices always compare equal.
        std::ranges::sort(nearby);
        const auto duplicates = std::ranges::unique(nearby);
        nearby.erase(duplicates.begin(), duplicates.end());
        if (nearby != reported) {
            m_handlers.on_nearby(nearby);
            reported = std::move(nearby);
        }

        pause(POLL_INTERVAL, stop);
    }

    // Closing the bus would stop discovery too, but only once the connection goes away.
    {
        const std::lock_guard bus_lock(m_bus_mutex);
        [[maybe_unused]]
        const int stopped = call_adapter(m_bus, m_adapter, "StopDiscovery");
    }

    if (error < 0) {
        m_handlers.on_failure(error);
    }
}

} // namespace hop::configurator
