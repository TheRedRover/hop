#include "ble/advertisement.hpp"
#include "ble/listener.hpp"
#include "device/device_id_reader.hpp"
#include "hop/log/log.hpp"
#include "hop/security/device_key.hpp"
#include "hop/security/setup_secret.hpp"
#include "hop/transport/ble/local_name.hpp"
#include "provisioning/completion_flag.hpp"
#include "provisioning/controller.hpp"
#include "wifi/network_manager.hpp"
#include "wifi/profile_cleanup.hpp"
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

using hop::daemon::provisioning::CompletionFlag;

/** Stops the event loop with the status that setup finished with. */
class LoopService final : public hop::daemon::provisioning::Service {
  public:
    /** Borrow the loop and the flag that records successful setup. */
    LoopService(sd_event* event, const CompletionFlag& flag) : m_event(event), m_flag(flag) {}

    /** Persist the acknowledgement before requesting a successful event loop exit. */
    void complete_setup() override {
        const int error = m_flag.create();
        if (error < 0) {
            hop::log::failure("Cannot create the setup completion flag: ", error);
            finish_with_failure();
            return;
        }

        sd_event_exit(m_event, EXIT_SUCCESS);
    }

    /** Request a failed exit from the event loop. */
    void finish_with_failure() override {
        sd_event_exit(m_event, EXIT_FAILURE);
    }

  private:
    sd_event* m_event;
    const CompletionFlag& m_flag;
};

/** Release the event loop. */
struct EventReleaser {
    /** Drop the owned event loop reference. */
    void operator()(sd_event* event) const noexcept {
        sd_event_unref(event);
    }
};

using EventPtr = std::unique_ptr<sd_event, EventReleaser>;

/** Flush pending messages and close the bus. */
struct BusCloser {
    /** Flush outgoing messages before closing the system bus. */
    void operator()(sd_bus* bus) const noexcept {
        sd_bus_flush_close_unref(bus);
    }
};

using BusPtr = std::unique_ptr<sd_bus, BusCloser>;

/** Daemon resources in dependency order. Destruction releases each user before its dependencies. */
struct Daemon {
    /** Keys every TLS session. */
    hop::security::DeviceKey device_key;
    EventPtr event;
    /** Closed before the loop is released. */
    BusPtr bus;
    /** Stops the loop. */
    std::unique_ptr<LoopService> service;
    /** Uses the bus, the loop and the service. */
    std::unique_ptr<hop::daemon::provisioning::Controller> controller;
    /** Uses the setup secret and passes requests to the controller. */
    std::unique_ptr<hop::daemon::ble::Listener> listener;
    std::unique_ptr<hop::daemon::ble::Advertisement> advertisement;
};

} // namespace

/** Skip completed setup or run until acknowledgement, shutdown or failure. */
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

    const char* directory = std::getenv("STATE_DIRECTORY");
    if (!directory) {
        hop::log::message(LOG_ERR, "Cannot find the state directory: $STATE_DIRECTORY is not set");
        return EXIT_FAILURE;
    }

    const CompletionFlag flag(directory);
    const int configured = flag.status();
    if (configured < 0) {
        hop::log::failure("Cannot check the setup completion flag: ", configured);
        return EXIT_FAILURE;
    }

    if (configured) {
        hop::log::message(LOG_INFO, "Setup was completed earlier");
        return EXIT_SUCCESS;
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

    // A candidate from an interrupted run can hold the device in a failed connection.
    error = hop::daemon::wifi::delete_stale_candidates(bus);
    if (error < 0) {
        hop::log::failure("Cannot clean up stale Wi-Fi candidates: ", error);
        return EXIT_FAILURE;
    }

    daemon.service = std::make_unique<LoopService>(event, flag);
    daemon.controller =
        std::make_unique<hop::daemon::provisioning::Controller>(std::move(wifi), *daemon.service);

    // Start listening first so the first connection can arrive as soon as BlueZ advertises.
    daemon.listener =
        hop::daemon::ble::Listener::create(event, daemon.device_key, *daemon.controller, error);
    if (!daemon.listener) {
        hop::log::failure("Cannot listen on the L2CAP channel: ", error);
        return EXIT_FAILURE;
    }

    // Treat loss of discoverability as a service failure so systemd can restart setup.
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
