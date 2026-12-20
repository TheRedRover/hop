#include "ble/advertisement.hpp"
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

/** Read the interface names of one object and report whether it can advertise. */
int can_advertise(sd_bus_message* reply, bool& found) {
    int result = sd_bus_message_enter_container(reply, 'a', "{sa{sv}}");
    if (result < 0) {
        return result;
    }

    while ((result = sd_bus_message_enter_container(reply, 'e', "sa{sv}")) > 0) {
        const char* interface = nullptr;
        result = sd_bus_message_read(reply, "s", &interface);
        if (result < 0) {
            return result;
        }

        if (interface == ADVERTISING_MANAGER_INTERFACE) {
            found = true;
        }

        result = sd_bus_message_skip(reply, "a{sv}");
        if (result < 0) {
            return result;
        }

        result = sd_bus_message_exit_container(reply);
        if (result < 0) {
            return result;
        }
    }

    if (result < 0) {
        return result;
    }

    return sd_bus_message_exit_container(reply);
}

/**
 * Find the adapter for advertising in a GetManagedObjects reply. With several adapters the
 * lowest path wins, so hci0 is preferred and the choice does not depend on reply order.
 *
 * @param adapter Receives the object path, or stays empty if no adapter can advertise.
 */
int find_adapter(sd_bus_message* reply, std::string& adapter) {
    int result = sd_bus_message_enter_container(reply, 'a', "{oa{sa{sv}}}");
    if (result < 0) {
        return result;
    }

    while ((result = sd_bus_message_enter_container(reply, 'e', "oa{sa{sv}}")) > 0) {
        const char* path = nullptr;
        result = sd_bus_message_read(reply, "o", &path);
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

        result = sd_bus_message_exit_container(reply);
        if (result < 0) {
            return result;
        }
    }

    if (result < 0) {
        return result;
    }

    return sd_bus_message_exit_container(reply);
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
                                                     Failure on_failure, int& error) {
    // The vtable must outlive the slot, so it is static. Callbacks find the object through
    // userdata.
    static const sd_bus_vtable VTABLE[] = {
        SD_BUS_VTABLE_START(0),
        SD_BUS_PROPERTY("Type", "s", get_type, 0, SD_BUS_VTABLE_PROPERTY_CONST),
        SD_BUS_PROPERTY("LocalName", "s", get_local_name, 0, SD_BUS_VTABLE_PROPERTY_CONST),
        SD_BUS_PROPERTY("Discoverable", "b", get_discoverable, 0, SD_BUS_VTABLE_PROPERTY_CONST),
        SD_BUS_METHOD("Release", "", "", on_release, 0),
        SD_BUS_VTABLE_END,
    };

    std::unique_ptr<Advertisement> advertisement(
        new Advertisement(bus, std::move(local_name), std::move(on_failure)));

    error = sd_bus_add_object_vtable(bus, &advertisement->m_object, OBJECT_PATH.data(),
                                     ADVERTISEMENT_INTERFACE.data(), VTABLE, advertisement.get());
    if (error < 0) {
        return nullptr;
    }

    error = sd_bus_call_method_async(bus, &advertisement->m_pending, BLUEZ.data(), "/",
                                     "org.freedesktop.DBus.ObjectManager", "GetManagedObjects",
                                     on_adapters_listed, advertisement.get(), "");
    if (error < 0) {
        return nullptr;
    }

    return advertisement;
}

Advertisement::Advertisement(sd_bus* bus, std::string local_name, Failure on_failure)
    : m_bus(bus), m_local_name(std::move(local_name)), m_on_failure(std::move(on_failure)) {}

Advertisement::~Advertisement() {
    sd_bus_slot_unref(m_pending);
    sd_bus_slot_unref(m_object);
}

int Advertisement::on_adapters_listed(sd_bus_message* reply, void* userdata, sd_bus_error*) {
    auto* advertisement = static_cast<Advertisement*>(userdata);
    advertisement->m_pending = sd_bus_slot_unref(advertisement->m_pending);

    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        advertisement->m_on_failure(describe("Cannot list Bluetooth adapters: ", error));
        return 0;
    }

    std::string adapter;
    const int result = find_adapter(reply, adapter);
    if (result < 0) {
        advertisement->m_on_failure(describe("Cannot read Bluetooth adapters: ", result));
        return 0;
    }

    if (adapter.empty()) {
        advertisement->m_on_failure("No Bluetooth adapter supports LE advertising");
        return 0;
    }

    const int sent = sd_bus_call_method_async(
        advertisement->m_bus, &advertisement->m_pending, BLUEZ.data(), adapter.c_str(),
        ADVERTISING_MANAGER_INTERFACE.data(), "RegisterAdvertisement", on_registered, advertisement,
        "oa{sv}", OBJECT_PATH.data(), 0);
    if (sent < 0) {
        advertisement->m_on_failure(describe("Cannot register the advertisement: ", sent));
    }

    return 0;
}

int Advertisement::on_registered(sd_bus_message* reply, void* userdata, sd_bus_error*) {
    auto* advertisement = static_cast<Advertisement*>(userdata);
    advertisement->m_pending = sd_bus_slot_unref(advertisement->m_pending);

    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        advertisement->m_on_failure(describe("BlueZ rejected the advertisement: ", error));
    }

    return 0;
}

int Advertisement::on_release(sd_bus_message* call, void* userdata, sd_bus_error*) {
    auto* advertisement = static_cast<Advertisement*>(userdata);
    const int result = sd_bus_reply_method_return(call, "");
    advertisement->m_on_failure("BlueZ released the advertisement");
    return result;
}

int Advertisement::get_local_name(sd_bus*, const char*, const char*, const char*,
                                  sd_bus_message* reply, void* userdata, sd_bus_error*) {
    const auto* advertisement = static_cast<const Advertisement*>(userdata);
    return sd_bus_message_append(reply, "s", advertisement->m_local_name.c_str());
}

} // namespace hop::daemon::ble
