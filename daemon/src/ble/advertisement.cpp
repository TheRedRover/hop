#include "ble/advertisement.hpp"
#include "dbus/message.hpp"
#include "event/callback.hpp"
#include "hop/log/log.hpp"
#include <cstring>
#include <string>
#include <string_view>
#include <utility>

namespace hop::daemon::ble {
namespace {

// sd-bus takes C strings. These views come from literals, so data() is null-terminated.
inline constexpr std::string_view OBJECT_PATH = "/hop/advertisement";
inline constexpr std::string_view BLUEZ = "org.bluez";
inline constexpr std::string_view ADVERTISEMENT_INTERFACE = "org.bluez.LEAdvertisement1";
inline constexpr std::string_view ADVERTISING_MANAGER_INTERFACE = "org.bluez.LEAdvertisingManager1";

/** A peripheral advertisement is connectable, so the configurator can open a channel. */
int get_type(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*,
             sd_bus_error*) {
    return sd_bus_message_append(reply, "s", "peripheral");
}

/**
 * Ask BlueZ for the General Discoverable flag on this advertisement only. Without it the
 * packet is empty unless the whole adapter is discoverable, and many scanners skip it.
 */
int get_discoverable(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply, void*,
                     sd_bus_error*) {
    return sd_bus_message_append(reply, "b", 1);
}

/** Report whether the interfaces of one object, a{sa{sv}}, include the advertising manager. */
int can_advertise(sd_bus_message* reply, bool& found) {
    return dbus::for_each_entry(reply, "sa{sv}", [&] {
        const char* interface = nullptr;
        const int result = sd_bus_message_read(reply, "s", &interface);
        if (result < 0) {
            return result;
        }

        if (interface == ADVERTISING_MANAGER_INTERFACE) {
            found = true;
        }

        return sd_bus_message_skip(reply, "a{sv}");
    });
}

/**
 * Find the adapter for advertising in a GetManagedObjects reply. With several adapters the
 * lowest path wins, so hci0 is preferred and the choice does not depend on reply order.
 *
 * @param adapter Receives the object path, or stays empty if no adapter can advertise.
 */
int find_adapter(sd_bus_message* reply, std::string& adapter) {
    return dbus::for_each_entry(reply, "oa{sa{sv}}", [&] {
        const char* path = nullptr;
        int result = sd_bus_message_read(reply, "o", &path);
        if (result < 0) {
            return result;
        }

        bool found = false;
        result = can_advertise(reply, found);
        if (result < 0) {
            return result;
        }

        if (found && (adapter.empty() || adapter > path)) {
            adapter = path;
        }

        return 0;
    });
}

/** Describe a failed D-Bus operation for on_failure. */
std::string describe(std::string_view operation, const sd_bus_error* error) {
    std::string reason(operation);
    reason += error->message ? error->message : error->name;
    return reason;
}

/** Describe a failed local operation with its negative errno value. */
std::string describe(std::string_view operation, int error) {
    std::string reason(operation);
    reason += std::strerror(-error);
    return reason;
}

} // namespace

std::unique_ptr<Advertisement> Advertisement::create(sd_bus* bus, std::string local_name,
                                                     int& error) {
    // The vtable must outlive the slot, so it is static. Callbacks find the object through
    // userdata.
    static const sd_bus_vtable VTABLE[] = {
        SD_BUS_VTABLE_START(0),
        SD_BUS_PROPERTY("Type", "s", get_type, 0, SD_BUS_VTABLE_PROPERTY_CONST),
        SD_BUS_PROPERTY("LocalName", "s", event::property_getter<&Advertisement::get_local_name>, 0,
                        SD_BUS_VTABLE_PROPERTY_CONST),
        SD_BUS_PROPERTY("Discoverable", "b", get_discoverable, 0, SD_BUS_VTABLE_PROPERTY_CONST),
        SD_BUS_METHOD("Release", "", "", event::bus_handler<&Advertisement::on_release>, 0),
        SD_BUS_VTABLE_END,
    };

    std::unique_ptr<Advertisement> advertisement(new Advertisement(bus, std::move(local_name)));

    error = sd_bus_add_object_vtable(bus, &advertisement->m_object, OBJECT_PATH.data(),
                                     ADVERTISEMENT_INTERFACE.data(), VTABLE, advertisement.get());
    if (error < 0) {
        return nullptr;
    }

    return advertisement;
}

Advertisement::Advertisement(sd_bus* bus, std::string local_name)
    : m_bus(bus), m_local_name(std::move(local_name)) {}

Advertisement::~Advertisement() {
    sd_bus_slot_unref(m_pending);
    sd_bus_slot_unref(m_object);
}

int Advertisement::register_async(Failure on_failure) {
    const int result = sd_bus_call_method_async(
        m_bus, &m_pending, BLUEZ.data(), "/", "org.freedesktop.DBus.ObjectManager",
        "GetManagedObjects", event::bus_handler<&Advertisement::on_adapters_listed>, this, "");
    if (result < 0) {
        return result;
    }

    m_on_failure = std::move(on_failure);
    return 0;
}

void Advertisement::on_adapters_listed(sd_bus_message* reply) {
    m_pending = sd_bus_slot_unref(m_pending);

    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        m_on_failure(describe("Cannot list Bluetooth adapters: ", error));
        return;
    }

    std::string adapter;
    const int result = find_adapter(reply, adapter);
    if (result < 0) {
        m_on_failure(describe("Cannot read Bluetooth adapters: ", result));
        return;
    }

    if (adapter.empty()) {
        m_on_failure("No Bluetooth adapter supports LE advertising");
        return;
    }

    const int sent = sd_bus_call_method_async(
        m_bus, &m_pending, BLUEZ.data(), adapter.c_str(), ADVERTISING_MANAGER_INTERFACE.data(),
        "RegisterAdvertisement", event::bus_handler<&Advertisement::on_registered>, this, "oa{sv}",
        OBJECT_PATH.data(), 0);
    if (sent < 0) {
        m_on_failure(describe("Cannot register the advertisement: ", sent));
    }
}

void Advertisement::on_registered(sd_bus_message* reply) {
    m_pending = sd_bus_slot_unref(m_pending);

    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        m_on_failure(describe("BlueZ rejected the advertisement: ", error));
    }
}

void Advertisement::on_release(sd_bus_message* call) {
    const int result = sd_bus_reply_method_return(call, "");
    if (result < 0) {
        log::failure("Cannot reply to Release: ", result);
    }

    m_on_failure("BlueZ released the advertisement");
}

int Advertisement::get_local_name(sd_bus_message* reply) const {
    return sd_bus_message_append(reply, "s", m_local_name.c_str());
}

} // namespace hop::daemon::ble
