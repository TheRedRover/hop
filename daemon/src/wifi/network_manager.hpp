#ifndef HOP_DAEMON_SRC_WIFI_NETWORK_MANAGER_HPP
#define HOP_DAEMON_SRC_WIFI_NETWORK_MANAGER_HPP

#include "hop/systemd/handle.hpp"
#include "wifi/wifi_connector.hpp"
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>

namespace hop::daemon::wifi {

/** Time limits of a Wi-Fi attempt. Tests shorten them. */
struct Timeouts {
    std::chrono::microseconds connection    = std::chrono::seconds(60); ///< The whole attempt.
    std::chrono::microseconds secrets_grace = std::chrono::seconds(2);  ///< Longest NEED_AUTH.
};

/**
 * Connects to Wi-Fi through NetworkManager's D-Bus API.
 *
 * One attempt runs at a time. Its profile stays in memory until the device runs it with an IPv4
 * address, and only then is it saved to disk. A failed attempt deletes its profile.
 */
class NetworkManager final : public WifiConnector {
  public:
    /**
     * Find the Wi-Fi device, delete the profiles that an interrupted run left, and create the
     * adapter. The calls block on D-Bus, so call this before the event loop runs.
     *
     * @param bus The system bus, attached to the event loop. It must outlive the adapter.
     * @param event The loop that runs D-Bus replies and timers. It must outlive the adapter.
     * @param timeouts Time limits of each attempt.
     * @param error Receives a negative errno-style value from find_wifi_device() or
     *              delete_stale_profiles() on failure.
     * @return The adapter, or nullptr if error is set.
     */
    [[nodiscard]]
    static std::unique_ptr<NetworkManager> create(sd_bus* bus, sd_event* event, Timeouts timeouts,
                                                  int& error);

    NetworkManager(const NetworkManager&)            = delete;
    NetworkManager& operator=(const NetworkManager&) = delete;

    /** Cancel the pending attempt. Its profile stays in NetworkManager until create() runs. */
    ~NetworkManager() override = default;

    /** Start an attempt with a fresh profile UUID. Return false if one is already running. */
    [[nodiscard]]
    bool connect_async(const hop::wifi::WifiCredentials& credentials, Callbacks callbacks) override;

  private:
    /** Borrow the bus and the loop, and use the given device. */
    NetworkManager(sd_bus* bus, sd_event* event, std::string device, Timeouts timeouts);

    // Requests to NetworkManager. Each returns at once, and its reply arrives in an on_* method.

    /** Ask which activation the device runs now. */
    void check_active_connection_async();

    /** Ask NetworkManager to write the profile to disk. */
    void save_profile_async();

    /** Stop following the device and delete the profile, then report the failure. */
    void fail_async(hop::provisioning::ResultCode code);

    // D-Bus replies and signals. sd-bus calls them from the event loop.

    /** Remember the profile and activation that AddAndActivateConnection2 created. */
    void on_activation_started(sd_bus_message* reply);

    /** Follow the device: wait for ACTIVATED, time a password request, or fail. */
    void on_device_state(sd_bus_message* signal);

    /** Save the profile if the device still runs our activation, otherwise fail. */
    void on_active_connection(sd_bus_message* reply);

    /** Report success, or fail if NetworkManager could not save the profile. */
    void on_profile_saved(sd_bus_message* reply);

    /** Report the stored failure once the profile is gone. */
    void on_profile_deleted(sd_bus_message* reply);

    // Timers. sd-event calls them from the event loop.

    /** Fail with Timeout: the attempt took longer than allowed. */
    void on_timeout();

    /** Fail with AuthenticationFailed: NEED_AUTH lasted longer than the grace period. */
    void on_secrets_timeout();

    // The end of an attempt.

    /** End the attempt and report that its outcome cannot be known. */
    void report_unresolved();

    /** End the attempt and report its outcome. */
    void report(std::optional<hop::provisioning::ResultCode> failure);

    /** What one attempt holds. Releasing it cancels every pending call, match and timer. */
    struct Attempt {
        Callbacks callbacks;         ///< Exactly one of them runs when the attempt ends.
        std::string profile_path;    ///< The profile NetworkManager created, once known.
        std::string activation_path; ///< The activation of that profile, once known.
        std::optional<hop::provisioning::ResultCode> failure; ///< Reported after deletion.
        systemd::BusSlot pending_call;              ///< The one D-Bus call in flight, if any.
        systemd::BusSlot device_state_subscription; ///< NetworkManager's device state changes.
        systemd::EventSource timer;                 ///< Deadline of the whole attempt.
        systemd::EventSource secrets_timer;         ///< Grace period of a NEED_AUTH state.
    };

    sd_bus* m_bus;
    sd_event* m_event;
    std::string m_device; // Object path of the Wi-Fi device.
    Timeouts m_timeouts;
    std::optional<Attempt> m_attempt;
};

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_NETWORK_MANAGER_HPP
