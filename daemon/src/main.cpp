#include "ble/advertisement.hpp"
#include "ble/listener.hpp"
#include "device/device_id_reader.hpp"
#include "hop/log/log.hpp"
#include "hop/transport/ble/local_name.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <systemd/sd-bus.h>
#include <systemd/sd-daemon.h>
#include <systemd/sd-event.h>

namespace {

/** Read the device ID from $CONFIGURATION_DIRECTORY/device-id. systemd sets the variable. */
std::optional<std::string> read_configured_device_id() {
    const char* directory = std::getenv("CONFIGURATION_DIRECTORY");
    if (!directory) {
        return std::nullopt;
    }

    std::ifstream file(std::filesystem::path(directory) / "device-id");
    if (!file) {
        return std::nullopt;
    }

    return hop::daemon::device::read_device_id(file);
}

/** Release the event loop. */
struct EventReleaser {
    void operator()(sd_event* event) const noexcept {
        sd_event_unref(event);
    }
};

using EventPtr = std::unique_ptr<sd_event, EventReleaser>;

/** Flush pending messages and close the bus. */
struct BusCloser {
    void operator()(sd_bus* bus) const noexcept {
        sd_bus_flush_close_unref(bus);
    }
};

using BusPtr = std::unique_ptr<sd_bus, BusCloser>;

} // namespace

/** Run hopd until systemd or the user stops it. */
int main() {
    const auto device_id = read_configured_device_id();
    if (!device_id) {
        hop::log::message(LOG_ERR,
                          "Cannot read the device ID from $CONFIGURATION_DIRECTORY/device-id");
        return EXIT_FAILURE;
    }

    sd_event* raw_event = nullptr;
    int error = sd_event_new(&raw_event);
    if (error < 0) {
        hop::log::failure("Cannot create the event loop: ", error);
        return EXIT_FAILURE;
    }

    const EventPtr event(raw_event);
    // Block SIGTERM and SIGINT and stop the loop with a success status when one arrives.
    error = sd_event_set_signal_exit(event.get(), true);
    if (error < 0) {
        hop::log::failure("Cannot handle stop signals: ", error);
        return EXIT_FAILURE;
    }

    // Declared after the loop so that the bus is closed first.
    sd_bus* raw_bus = nullptr;
    error = sd_bus_open_system(&raw_bus);
    if (error < 0) {
        hop::log::failure("Cannot open system D-Bus: ", error);
        return EXIT_FAILURE;
    }

    const BusPtr bus(raw_bus);
    error = sd_bus_attach_event(bus.get(), event.get(), SD_EVENT_PRIORITY_NORMAL);
    if (error < 0) {
        hop::log::failure("Cannot attach D-Bus to the event loop: ", error);
        return EXIT_FAILURE;
    }

    // Without the bus hopd can reach neither NetworkManager nor BlueZ. Stop the loop with a
    // failure status so that systemd starts hopd again.
    error = sd_bus_set_exit_on_disconnect(bus.get(), true);
    if (error < 0) {
        hop::log::failure("Cannot exit on D-Bus disconnect: ", error);
        return EXIT_FAILURE;
    }

    // Listen before advertising, so a configurator never finds a device it cannot reach.
    const auto listener = hop::daemon::ble::Listener::create(event.get(), error);
    if (!listener) {
        hop::log::failure("Cannot listen on the L2CAP channel: ", error);
        return EXIT_FAILURE;
    }

    // Without advertising no configurator can find the device, so losing it is fatal.
    const auto on_failure = [&event](std::string_view reason) {
        hop::log::message(LOG_ERR, reason);
        sd_event_exit(event.get(), EXIT_FAILURE);
    };

    // The device ID is valid, so the local name always exists.
    auto local_name = hop::transport::ble::make_local_name(*device_id).value_or("");
    const auto advertisement =
        hop::daemon::ble::Advertisement::create(bus.get(), std::move(local_name), error);
    if (!advertisement) {
        hop::log::failure("Cannot export the advertisement: ", error);
        return EXIT_FAILURE;
    }

    error = advertisement->register_async(on_failure);
    if (error < 0) {
        hop::log::failure("Cannot register the advertisement: ", error);
        return EXIT_FAILURE;
    }

    hop::log::message(LOG_INFO, "Ready");
    sd_notify(0, "READY=1");
    const int status = sd_event_loop(event.get());
    sd_notify(0, "STOPPING=1");

    if (status < 0) {
        hop::log::failure("Event loop failed: ", status);
        return EXIT_FAILURE;
    }

    return status;
}
