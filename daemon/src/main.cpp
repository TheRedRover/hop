#include "ble/advertisement.hpp"
#include "ble/listener.hpp"
#include "device/device_id_reader.hpp"
#include "hop/log/log.hpp"
#include "hop/security/device_key.hpp"
#include "hop/security/setup_secret.hpp"
#include "hop/transport/ble/local_name.hpp"
#include "provisioning/controller.hpp"
#include "storage/file_store.hpp"
#include "wifi/network_manager.hpp"
#include <cerrno>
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

/** Read the setup secret from $CONFIGURATION_DIRECTORY/setup-secret. */
std::optional<hop::security::Secret> read_configured_setup_secret(int& error) {
    const char* directory = std::getenv("CONFIGURATION_DIRECTORY");
    if (!directory) {
        error = -ENOENT;
        return std::nullopt;
    }

    const auto path = std::filesystem::path(directory) / "setup-secret";
    return hop::security::read_setup_secret(path.c_str(), error);
}

/** Find the state file in $STATE_DIRECTORY. systemd sets the variable. */
std::optional<std::filesystem::path> find_state_file() {
    const char* directory = std::getenv("STATE_DIRECTORY");
    if (!directory) {
        return std::nullopt;
    }

    return std::filesystem::path(directory) / "state";
}

/** Stops the event loop with the status that setup finished with. */
class LoopService final : public hop::daemon::provisioning::Service {
  public:
    explicit LoopService(sd_event* event) : m_event(event) {}

    void finish_with_success() override {
        sd_event_exit(m_event, EXIT_SUCCESS);
    }

    void finish_with_failure() override {
        sd_event_exit(m_event, EXIT_FAILURE);
    }

  private:
    sd_event* m_event;
};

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

/**
 * Everything hopd runs, in dependency order. Each member uses only members declared above it,
 * and members are destroyed from the bottom up, so no member outlives what it refers to.
 */
struct Daemon {
    /** Keys every TLS session. */
    hop::security::DeviceKey device_key;
    EventPtr event;
    /** Closed before the loop is released. */
    BusPtr bus;
    std::unique_ptr<hop::daemon::storage::FileStore> store;
    /** Stops the loop. */
    std::unique_ptr<LoopService> service;
    /** Uses the bus, the loop, the store and the service. */
    std::unique_ptr<hop::daemon::provisioning::Controller> controller;
    /** Uses the setup secret and passes requests to the controller. */
    std::unique_ptr<hop::daemon::ble::Listener> listener;
    std::unique_ptr<hop::daemon::ble::Advertisement> advertisement;
};

} // namespace

/** Run hopd until systemd or the user stops it. */
int main() {
    const auto device_id = read_configured_device_id();
    if (!device_id) {
        hop::log::message(LOG_ERR,
                          "Cannot read the device ID from $CONFIGURATION_DIRECTORY/device-id");
        return EXIT_FAILURE;
    }

    int error = 0;
    auto setup_secret = read_configured_setup_secret(error);
    if (!setup_secret) {
        hop::log::failure(
            "Cannot read the setup secret from $CONFIGURATION_DIRECTORY/setup-secret: ", error);
        return EXIT_FAILURE;
    }

    const auto state_file = find_state_file();
    if (!state_file) {
        hop::log::message(LOG_ERR, "Cannot find the state directory: $STATE_DIRECTORY is not set");
        return EXIT_FAILURE;
    }

    Daemon daemon;
    daemon.device_key = {*device_id, std::move(*setup_secret)};

    sd_event* raw_event = nullptr;
    error = sd_event_new(&raw_event);
    if (error < 0) {
        hop::log::failure("Cannot create the event loop: ", error);
        return EXIT_FAILURE;
    }

    daemon.event.reset(raw_event);
    sd_event* const event = daemon.event.get();
    // Block SIGTERM and SIGINT and stop the loop with a success status when one arrives.
    error = sd_event_set_signal_exit(event, true);
    if (error < 0) {
        hop::log::failure("Cannot handle stop signals: ", error);
        return EXIT_FAILURE;
    }

    sd_bus* raw_bus = nullptr;
    error = sd_bus_open_system(&raw_bus);
    if (error < 0) {
        hop::log::failure("Cannot open system D-Bus: ", error);
        return EXIT_FAILURE;
    }

    daemon.bus.reset(raw_bus);
    sd_bus* const bus = daemon.bus.get();
    error = sd_bus_attach_event(bus, event, SD_EVENT_PRIORITY_NORMAL);
    if (error < 0) {
        hop::log::failure("Cannot attach D-Bus to the event loop: ", error);
        return EXIT_FAILURE;
    }

    // Without the bus hopd can reach neither NetworkManager nor BlueZ. Stop the loop with a
    // failure status so that systemd starts hopd again.
    error = sd_bus_set_exit_on_disconnect(bus, true);
    if (error < 0) {
        hop::log::failure("Cannot exit on D-Bus disconnect: ", error);
        return EXIT_FAILURE;
    }

    // Blocks while it finds the Wi-Fi device, which is fine before the loop runs.
    auto wifi = hop::daemon::wifi::NetworkManager::create(bus, event, error);
    if (!wifi) {
        hop::log::failure("Cannot find the Wi-Fi device: ", error);
        return EXIT_FAILURE;
    }

    daemon.store = std::make_unique<hop::daemon::storage::FileStore>(*state_file);
    daemon.service = std::make_unique<LoopService>(event);
    daemon.controller = std::make_unique<hop::daemon::provisioning::Controller>(
        std::move(wifi), *daemon.store, *daemon.service);

    const auto startup = daemon.controller->start();
    if (startup == hop::daemon::provisioning::StartupResult::AlreadyCompleted) {
        hop::log::message(LOG_INFO, "Setup was completed earlier");
        return EXIT_SUCCESS;
    }

    if (startup == hop::daemon::provisioning::StartupResult::StorageError) {
        return EXIT_FAILURE;
    }

    // start() may already have stopped the loop, for example when the lookup of an interrupted
    // Wi-Fi connection could not be sent. Exit before BLE is started.
    int exit_code = EXIT_SUCCESS;
    if (sd_event_get_exit_code(event, &exit_code) >= 0) {
        return exit_code;
    }

    // Listen before advertising, so a configurator never finds a device it cannot reach.
    daemon.listener =
        hop::daemon::ble::Listener::create(event, daemon.device_key, *daemon.controller, error);
    if (!daemon.listener) {
        hop::log::failure("Cannot listen on the L2CAP channel: ", error);
        return EXIT_FAILURE;
    }

    // Without advertising no configurator can find the device, so losing it is fatal.
    const auto on_failure = [event](std::string_view reason) {
        hop::log::message(LOG_ERR, reason);
        sd_event_exit(event, EXIT_FAILURE);
    };

    // The device ID is valid, so the local name always exists.
    auto local_name = hop::transport::ble::make_local_name(*device_id).value_or("");
    daemon.advertisement =
        hop::daemon::ble::Advertisement::create(bus, std::move(local_name), error);
    if (!daemon.advertisement) {
        hop::log::failure("Cannot export the advertisement: ", error);
        return EXIT_FAILURE;
    }

    error = daemon.advertisement->register_async(on_failure);
    if (error < 0) {
        hop::log::failure("Cannot register the advertisement: ", error);
        return EXIT_FAILURE;
    }

    hop::log::message(LOG_INFO, "Ready");
    sd_notify(0, "READY=1");
    const int status = sd_event_loop(event);
    sd_notify(0, "STOPPING=1");

    if (status < 0) {
        hop::log::failure("Event loop failed: ", status);
        return EXIT_FAILURE;
    }

    return status;
}
