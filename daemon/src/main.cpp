#include "ble/advertisement.hpp"
#include "ble/listener.hpp"
#include "hop/device/device_id.hpp"
#include "hop/log/log.hpp"
#include "hop/security/pre_shared_key.hpp"
#include "hop/security/tls_session.hpp"
#include "hop/transport/ble/local_name.hpp"
#include "provisioning/completion_flag.hpp"
#include "provisioning/controller.hpp"
#include "provisioning/service.hpp"
#include "systemd/handle.hpp"
#include "wifi/network_manager.hpp"
#include "wifi/profile_cleanup.hpp"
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

using hop::daemon::provisioning::read_completion_flag;
using hop::daemon::provisioning::write_completion_flag;

// The files of the configuration directory, written when the device is made.
inline constexpr std::string_view DEVICE_ID_FILE = "device-id";
inline constexpr std::string_view PSK_FILE       = "psk";

/** Read the device ID from the first line of a file, or return nullopt if it has none. */
std::optional<std::string> read_device_id(const std::filesystem::path& path) {
    std::ifstream file(path);
    std::string line;

    if (!std::getline(file, line) || !hop::device::is_valid_id(line)) {
        return std::nullopt;
    }

    return line;
}

/** Ends setup by stopping the event loop, which makes main() return. */
class LoopService final : public hop::daemon::provisioning::Service {
  public:
    /** Borrow the loop and the state directory that keeps the completion flag. */
    LoopService(sd_event* loop, const char* state_directory)
        : m_loop(loop), m_state_directory(state_directory) {}

    /** Write the completion flag, then stop hopd successfully. */
    void complete_setup() override {
        if (const int error = write_completion_flag(m_state_directory); error < 0) {
            hop::log::failure("Cannot write the completion flag: ", error);
            finish_with_failure();
            return;
        }

        hop::log::message(LOG_INFO, "Setup is complete");
        sd_event_exit(m_loop, EXIT_SUCCESS);
    }

    /** Stop hopd with a failure status, so that systemd starts it again. */
    void finish_with_failure() override {
        sd_event_exit(m_loop, EXIT_FAILURE);
    }

  private:
    sd_event* m_loop;
    const char* m_state_directory;
};

} // namespace

/** Exit at once if setup finished earlier. Otherwise offer setup over BLE until it ends. */
int main() {
    // systemd sets both directories from ConfigurationDirectory= and StateDirectory=.
    const char* configuration = std::getenv("CONFIGURATION_DIRECTORY");
    if (configuration == nullptr) {
        hop::log::message(LOG_ERR, "Cannot find the configuration directory: "
                                   "$CONFIGURATION_DIRECTORY is not set");
        return EXIT_FAILURE;
    }

    const std::optional<std::string> device_id =
        read_device_id(std::filesystem::path(configuration) / DEVICE_ID_FILE);
    if (!device_id.has_value()) {
        hop::log::message(LOG_ERR,
                          "Cannot read the device ID from $CONFIGURATION_DIRECTORY/device-id");
        return EXIT_FAILURE;
    }

    int error           = 0;
    const auto psk_path = std::filesystem::path(configuration) / PSK_FILE;
    std::optional<hop::security::PreSharedKey> psk =
        hop::security::PreSharedKey::read_file(psk_path.c_str(), error);
    if (!psk.has_value()) {
        hop::log::failure("Cannot read the key from $CONFIGURATION_DIRECTORY/psk: ", error);
        return EXIT_FAILURE;
    }

    const hop::security::TlsCredentials credentials{*device_id, *psk};
    psk.reset(); // Wipe the copy immediately. Only credentials object owns it.

    const char* state = std::getenv("STATE_DIRECTORY");
    if (state == nullptr) {
        hop::log::message(LOG_ERR, "Cannot find the state directory: $STATE_DIRECTORY is not set");
        return EXIT_FAILURE;
    }

    const int finished = read_completion_flag(state);
    if (finished < 0) {
        hop::log::failure("Cannot read the completion flag: ", finished);
        return EXIT_FAILURE;
    }

    // A configured device needs neither BLE nor NetworkManager, so stop before touching them.
    if (finished == 1) {
        hop::log::message(LOG_INFO, "Setup was completed earlier");
        return EXIT_SUCCESS;
    }

    // Declared before everything that uses them, so they are released last.
    hop::daemon::systemd::EventLoop event_loop;
    hop::daemon::systemd::Bus system_bus;

    error = sd_event_new(event_loop.reset_and_get_address());
    if (error < 0) {
        hop::log::failure("Cannot create the event loop: ", error);
        return EXIT_FAILURE;
    }

    sd_event* const loop = event_loop.get();

    // SIGTERM and SIGINT stop the loop with a success status, as systemctl stop expects.
    error = sd_event_set_signal_exit(loop, 1);
    if (error < 0) {
        hop::log::failure("Cannot handle stop signals: ", error);
        return EXIT_FAILURE;
    }

    error = sd_bus_open_system(system_bus.reset_and_get_address());
    if (error < 0) {
        hop::log::failure("Cannot open the system bus: ", error);
        return EXIT_FAILURE;
    }

    sd_bus* const bus = system_bus.get();

    error = sd_bus_attach_event(bus, loop, SD_EVENT_PRIORITY_NORMAL);
    if (error < 0) {
        hop::log::failure("Cannot attach the system bus to the event loop: ", error);
        return EXIT_FAILURE;
    }

    // Without the bus hopd reaches neither NetworkManager nor BlueZ. Stop the loop with a
    // failure status, so that systemd starts hopd again.
    error = sd_bus_set_exit_on_disconnect(bus, 1);
    if (error < 0) {
        hop::log::failure("Cannot exit when the system bus disconnects: ", error);
        return EXIT_FAILURE;
    }

    // Blocks on D-Bus, which is fine before the loop runs.
    auto wifi = hop::daemon::wifi::NetworkManager::create(bus, loop, {}, error);
    if (!wifi) {
        hop::log::failure("Cannot find the Wi-Fi device: ", error);
        return EXIT_FAILURE;
    }

    // A profile from an interrupted run could hold the device in a failed connection. Blocks
    // too, which also ensures that no stale profile is left once configurators can connect.
    error = hop::daemon::wifi::delete_stale_profiles(bus);
    if (error < 0) {
        hop::log::failure("Cannot list the Wi-Fi profiles: ", error);
        return EXIT_FAILURE;
    }

    LoopService service(loop, state);
    hop::daemon::provisioning::Controller controller(std::move(wifi), service);

    // Listen first, so a configurator that sees the advertisement can connect at once.
    const auto listener = hop::daemon::ble::Listener::create(loop, credentials, controller, error);
    if (!listener) {
        hop::log::failure("Cannot listen for configurators: ", error);
        return EXIT_FAILURE;
    }

    // Nobody can find a device that does not advertise, so a stop ends hopd for a restart.
    const auto advertisement = hop::daemon::ble::Advertisement::create(
        bus, hop::transport::ble::make_local_name(*device_id),
        [loop] { sd_event_exit(loop, EXIT_FAILURE); }, error);
    if (!advertisement) {
        hop::log::failure("Cannot advertise: ", error);
        return EXIT_FAILURE;
    }

    hop::log::message(LOG_INFO, "Ready");
    sd_notify(0, "READY=1");

    const int status = sd_event_loop(loop);
    sd_notify(0, "STOPPING=1");

    if (status < 0) {
        hop::log::failure("The event loop failed: ", status);
        return EXIT_FAILURE;
    }

    return status;
}
