#include "ble/advertisement.hpp"
#include "hop/log/log.hpp"
#include "hop/systemd/bus_error.hpp"
#include "hop/systemd/callback.hpp"
#include <string>
#include <string_view>
#include <utility>

namespace hop::daemon::ble {
namespace {

using systemd::bus_handler;
using systemd::method_handler;
using systemd::property_getter;

// sd-bus takes C strings. All views come from literals, so data() is null-terminated.
inline constexpr std::string_view OBJECT_PATH                   = "/hop/advertisement";
inline constexpr std::string_view BLUEZ                         = "org.bluez";
inline constexpr std::string_view ADVERTISEMENT_INTERFACE       = "org.bluez.LEAdvertisement1";
inline constexpr std::string_view ADVERTISING_MANAGER_INTERFACE = "org.bluez.LEAdvertisingManager1";

inline constexpr std::string_view OBJECT_MANAGER_INTERFACE = "org.freedesktop.DBus.ObjectManager";

/** Advertise as a peripheral, which a configurator can connect to. */
int get_type(sd_bus* /*bus*/, const char* /*path*/, const char* /*interface*/,
             const char* /*property*/, sd_bus_message* reply, void* /*userdata*/,
             sd_bus_error* /*error*/) {
    return sd_bus_message_append(reply, "s", "peripheral");
}

/** Make the device visible to scans, without changing the discoverable setting of the adapter. */
int get_discoverable(sd_bus* /*bus*/, const char* /*path*/, const char* /*interface*/,
                     const char* /*property*/, sd_bus_message* reply, void* /*userdata*/,
                     sd_bus_error* /*error*/) {
    return sd_bus_message_append(reply, "b", 1);
}

/**
 * Find the first adapter that can advertise in a GetManagedObjects reply, a{oa{sa{sv}}}: every
 * BlueZ object with its interfaces and their properties.
 *
 * @param reply The reply.
 * @param adapter Receives the object path of the adapter, or stays empty if none can advertise.
 * @return 0, or a negative errno-style value for a malformed reply.
 */
int find_adapter(sd_bus_message* reply, std::string& adapter) {
    int result = sd_bus_message_enter_container(reply, 'a', "{oa{sa{sv}}}");
    if (result < 0) {
        return result;
    }

    // By object:
    while ((result = sd_bus_message_enter_container(reply, 'e', "oa{sa{sv}}")) > 0) {
        const char* path = nullptr;
        result           = sd_bus_message_read(reply, "o", &path);
        if (result >= 0) {
            result = sd_bus_message_enter_container(reply, 'a', "{sa{sv}}");
        }

        if (result < 0) {
            return result;
        }

        // By interface. The rest of the reply is not needed once the adapter is found.
        while ((result = sd_bus_message_enter_container(reply, 'e', "sa{sv}")) > 0) {
            const char* interface = nullptr;
            result                = sd_bus_message_read(reply, "s", &interface);
            if (result < 0) {
                return result;
            }

            if (interface == ADVERTISING_MANAGER_INTERFACE) {
                adapter = path;
                return 0;
            }

            result = sd_bus_message_skip(reply, "a{sv}");
            if (result >= 0) {
                result = sd_bus_message_exit_container(reply);
            }

            if (result < 0) {
                return result;
            }
        }

        if (result >= 0) {
            result = sd_bus_message_exit_container(reply);
        }

        if (result >= 0) {
            result = sd_bus_message_exit_container(reply);
        }

        if (result < 0) {
            return result;
        }
    }

    return result < 0 ? result : 0;
}

} // namespace

std::unique_ptr<Advertisement> Advertisement::create(sd_bus* bus, std::string local_name,
                                                     StopHandler on_stopped, int& error) {
    // The properties BlueZ reads and the method it calls. sd-bus keeps a pointer to this table,
    // so it is static, and passes the advertisement to the callbacks as userdata.
    static const sd_bus_vtable VTABLE[] = {
        SD_BUS_VTABLE_START(0),
        SD_BUS_PROPERTY("Type", "s", get_type, 0, SD_BUS_VTABLE_PROPERTY_CONST),
        SD_BUS_PROPERTY("LocalName", "s", property_getter<&Advertisement::append_local_name>, 0,
                        SD_BUS_VTABLE_PROPERTY_CONST),
        SD_BUS_PROPERTY("Discoverable", "b", get_discoverable, 0, SD_BUS_VTABLE_PROPERTY_CONST),
        SD_BUS_METHOD("Release", "", "", method_handler<&Advertisement::on_release>, 0),
        SD_BUS_VTABLE_END,
    };

    std::unique_ptr<Advertisement> advertisement(
        new Advertisement(bus, std::move(local_name), std::move(on_stopped)));

    error = sd_bus_add_object_vtable(bus, advertisement->m_object.reset_and_get_address(),
                                     OBJECT_PATH.data(), ADVERTISEMENT_INTERFACE.data(), VTABLE,
                                     advertisement.get());
    if (error < 0) {
        return nullptr;
    }

    // BlueZ lists every adapter, connected device and service it knows, with their interfaces.
    error = sd_bus_call_method_async(
        bus, advertisement->m_pending_call.reset_and_get_address(), BLUEZ.data(), "/",
        OBJECT_MANAGER_INTERFACE.data(), "GetManagedObjects",
        bus_handler<&Advertisement::on_objects_listed>, advertisement.get(), "");
    if (error < 0) {
        return nullptr;
    }

    return advertisement;
}

Advertisement::Advertisement(sd_bus* bus, std::string local_name, StopHandler on_stopped)
    : m_bus(bus), m_local_name(std::move(local_name)), m_on_stopped(std::move(on_stopped)) {}

void Advertisement::on_objects_listed(sd_bus_message* reply) {
    m_pending_call.reset();

    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        systemd::log_bus_error("Cannot list Bluetooth adapters: ", error);
        m_on_stopped();
        return;
    }

    std::string adapter;
    if (const int result = find_adapter(reply, adapter); result < 0) {
        log::failure("Cannot read the Bluetooth adapters: ", result);
        m_on_stopped();
        return;
    }

    if (adapter.empty()) {
        log::message(LOG_ERR, "No Bluetooth adapter can advertise");
        m_on_stopped();
        return;
    }

    // BlueZ reads the properties above before it replies, so a blocking call would deadlock:
    // hopd could not answer while it waits. The empty dictionary holds registration options,
    // of which BlueZ defines none.
    const int result = sd_bus_call_method_async(
        m_bus, m_pending_call.reset_and_get_address(), BLUEZ.data(), adapter.c_str(),
        ADVERTISING_MANAGER_INTERFACE.data(), "RegisterAdvertisement",
        bus_handler<&Advertisement::on_registered>, this, "oa{sv}", OBJECT_PATH.data(), 0);
    if (result < 0) {
        log::failure("Cannot register the advertisement: ", result);
        m_on_stopped();
        return;
    }

    log::message(LOG_INFO, "Registering the advertisement with ", adapter);
}

void Advertisement::on_registered(sd_bus_message* reply) {
    m_pending_call.reset();

    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        systemd::log_bus_error("BlueZ rejected the advertisement: ", error);
        m_on_stopped();
        return;
    }

    log::message(LOG_INFO, "Advertising as ", m_local_name);
}

void Advertisement::on_release(sd_bus_message* call) {
    const int result = sd_bus_reply_method_return(call, "");
    if (result < 0) {
        log::failure("Cannot answer the release of the advertisement: ", result);
    }

    log::message(LOG_ERR, "BlueZ stopped the advertisement");
    m_on_stopped();
}

int Advertisement::append_local_name(sd_bus_message* reply) {
    return sd_bus_message_append(reply, "s", m_local_name.c_str());
}

} // namespace hop::daemon::ble
