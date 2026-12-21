#ifndef HOP_DAEMON_SRC_WIFI_NETWORK_MANAGER_HPP
#define HOP_DAEMON_SRC_WIFI_NETWORK_MANAGER_HPP

#include "event/registration.hpp"
#include "wifi/activation.hpp"
#include "wifi/connection_uuid.hpp"
#include <chrono>
#include <memory>
#include <string>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>

namespace hop::daemon::wifi {

/** Time limits of a Wi-Fi connection. Tests shorten them. */
struct Timeouts {
    /** Deadline for activation, verification and saving the profile. */
    std::chrono::microseconds connection = std::chrono::seconds(60);
    /** Time in NEED_AUTH before the adapter reports an authentication failure. */
    std::chrono::microseconds secrets_grace = std::chrono::seconds(2);
};

/**
 * Connect to Wi-Fi through the NetworkManager D-Bus API.
 *
 * Only one attempt can run at a time. Its profile stays in memory until the device
 * uses that profile and has an IPv4 configuration.
 */
class NetworkManager final : public Activation {
  public:
    /**
     * Find the Wi-Fi device. The lookup blocks on D-Bus, so call this before the event loop runs.
     *
     * @param bus Borrowed system bus attached to the event loop.
     * @param event Borrowed loop that dispatches D-Bus replies and timeouts.
     * @param error Receives a negative errno-style value on failure, -ENODEV without a Wi-Fi
     *              device or -ENOTUNIQ with more than one.
     * @param timeouts Deadlines for activation and password requests.
     */
    static std::unique_ptr<NetworkManager> create(sd_bus* bus, sd_event* event, int& error,
                                                  Timeouts timeouts = {});

    NetworkManager(const NetworkManager&) = delete;
    NetworkManager& operator=(const NetworkManager&) = delete;

    /** Cancel local callbacks without changing the profile in NetworkManager. */
    ~NetworkManager() override = default;

    /**
     * Start an asynchronous Wi-Fi attempt with a fresh profile UUID.
     * @return True if queued for later completion, false if busy or unable to start.
     */
    [[nodiscard]]
    bool start_async(const hop::wifi::WifiCredentials& credentials, Callbacks callbacks) override;

    /**
     * Start Wi-Fi asynchronously with a UUID the Pi tool can use for cleanup.
     * @return True if started. On false neither callback runs.
     */
    [[nodiscard]]
    bool start_with_uuid_async(ConnectionUuid uuid, const hop::wifi::WifiCredentials& credentials,
                               Callbacks callbacks);

    /**
     * Delete unsaved profiles that hopd created, left behind when an earlier process stopped
     * during an attempt. A stuck candidate can keep the device from its previous network.
     * Blocks on D-Bus, so call it before the event loop runs and never while an attempt is active.
     *
     * @return 0, or a negative errno if the profiles cannot be listed. Other errors are logged.
     */
    [[nodiscard]]
    int delete_stale_candidates();

  private:
    /** Use the selected device and borrow the bus and event loop. */
    NetworkManager(sd_bus* bus, sd_event* event, std::string device, Timeouts timeouts);

    /** Remember the profile and activation paths returned by AddAndActivateConnection2. */
    void on_activation_started(sd_bus_message* reply);

    /** Track password requests and start asynchronous verification or deletion as needed. */
    void on_device_state(sd_bus_message* signal);

    /** Ask asynchronously which activation the device is using now. */
    void request_active_connection_async();

    /** Save the profile only if the device still uses this activation, otherwise delete it. */
    void verify_active_connection(sd_bus_message* reply);

    /** Request an asynchronous save to disk and handle Update2 in on_profile_saved(). */
    void save_profile_async();

    /** Report success or start asynchronous deletion if NetworkManager rejected the save. */
    void on_profile_saved(sd_bus_message* reply);

    /** Schedule an asynchronous password timeout. Return a negative errno on failure. */
    int start_secrets_timer_async();

    /** Start asynchronous cleanup after a prolonged password request. */
    void on_secrets_timeout();

    /** Abort the attempt and asynchronously delete the candidate if its path is known. */
    void on_timeout();

    /** Request asynchronous deletion if the profile is known, or report an unknown outcome. */
    void fail_async(hop::provisioning::ResultCode code);

    /** Report the original failure once NetworkManager confirms deletion. */
    void on_profile_deleted(sd_bus_message* reply);

    /** Release the operation and notify the caller that the outcome is unknown. */
    void report_unresolved();

    /** Release the pending calls, signal match and timers before notifying the caller. */
    void release_and_report(std::optional<hop::provisioning::ResultCode> failure);

    sd_bus* m_bus;
    sd_event* m_event;
    /** Object path of the Wi-Fi device. */
    std::string m_device;
    Timeouts m_timeouts;

    /** Per-attempt data and registrations released before the terminal callback. */
    struct Operation {
        Callbacks callbacks;
        std::string profile_path;
        std::string activation_path;
        std::optional<hop::provisioning::ResultCode> failure;
        event::BusSlot pending_call;
        event::BusSlot state_match;
        event::Source timer;
        event::Source secrets_timer;
    };
    std::optional<Operation> m_operation;
};

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_NETWORK_MANAGER_HPP
