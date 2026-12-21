#ifndef HOP_DAEMON_SRC_WIFI_NETWORK_MANAGER_HPP
#define HOP_DAEMON_SRC_WIFI_NETWORK_MANAGER_HPP

#include "event/registration.hpp"
#include "wifi/activation.hpp"
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>

namespace hop::daemon::wifi {

/** Time limits of a Wi-Fi connection. Tests shorten them. */
struct Timeouts {
    /** Longest wait from the request to an activated device with an address. */
    std::chrono::microseconds connection = std::chrono::seconds(60);
    /** How long a request for secrets may last before the passphrase counts as rejected. */
    std::chrono::microseconds secrets_grace = std::chrono::seconds(2);
};

/**
 * Connect to Wi-Fi through the NetworkManager D-Bus API.
 *
 * A profile is created in memory and written to disk only after the device is activated with an
 * IPv4 address, so a failed attempt or a reboot leaves no profile behind. One connection runs at
 * a time.
 */
class NetworkManager final : public Activation {
  public:
    /**
     * Find the Wi-Fi device. The lookup blocks on D-Bus, so call this before the event loop runs.
     *
     * @param error Receives a negative errno-style value on failure, -ENODEV without a Wi-Fi
     * device or -ENOTUNIQ with more than one.
     */
    static std::unique_ptr<NetworkManager> create(sd_bus* bus, sd_event* event, int& error,
                                                  Timeouts timeouts = {});

    NetworkManager(const NetworkManager&) = delete;
    NetworkManager& operator=(const NetworkManager&) = delete;
    ~NetworkManager() override = default;

    [[nodiscard]]
    bool start_async(ActivationId activation, hop::wifi::WifiCredentials credentials,
                     Callbacks callbacks) override;

    [[nodiscard]]
    bool find_outcome_async(ActivationId activation, Callbacks callbacks,
                            std::optional<hop::provisioning::ResultCode> cleanup = {}) override;

  private:
    NetworkManager(sd_bus* bus, sd_event* event, std::string device, Timeouts timeouts);

    /** The reply to AddAndActivateConnection2 from start_async(). */
    void on_activation_started(sd_bus_message* reply);

    /** The reply to GetConnectionByUuid from find_outcome_async(). */
    void on_profile_found(sd_bus_message* reply);

    /** The device's StateChanged signal, watched while a connection runs. */
    void on_device_state(sd_bus_message* signal);

    /** The reply to Delete from fail_async(). */
    void on_deleted(sd_bus_message* reply);

    /** The reply to Update2 from save_profile_async(). */
    void on_saved(sd_bus_message* reply);

    /** The grace period from start_secrets_timer() ran out. */
    void on_secrets_timeout();

    /** The connection timer set by start_async() or find_outcome_async() expired. */
    void on_timeout();

    /** Read what the device is doing with the profile found by find_outcome_async(). */
    void check_device(sd_bus_message* reply);

    /** Leave the UUID available for recovery when the outcome is uncertain. */
    void report_unresolved();

    /** Start the grace period for a request for secrets. */
    int start_secrets_timer();

    /** Verify both new and recovered connections under the original connection deadline. */
    void verify_connection();

    /** Fetch one property without blocking BLE or timer callbacks. */
    void get_property(const std::string& path, std::string_view interface, const char* name,
                      sd_bus_message_handler_t handler);

    /** Stop for recovery on a failed D-Bus call or malformed verification reply. */
    [[nodiscard]]
    bool verification_ok(int result, std::string_view operation);

    /** Check that the selected device still owns the expected activation. */
    void on_active_path(sd_bus_message* reply);

    /** Match the active connection to this attempt's profile and UUID. */
    void on_active_properties(sd_bus_message* reply);

    /** Recover the expected SSID from the profile and compare it with any live request. */
    void on_profile_settings(sd_bus_message* reply);

    /** Locate the access point currently associated with the selected device. */
    void on_access_point(sd_bus_message* reply);

    /** Compare the actual network name byte for byte with the profile. */
    void on_ssid(sd_bus_message* reply);

    /** Confirm a usable address on the candidate's IPv4 configuration. */
    void on_addresses(sd_bus_message* reply);

    /** Write the active profile to disk. Success is reported from on_saved(). */
    void save_profile_async();

    /** Delete the profile, which also disconnects it. The failure is reported from on_deleted(). */
    void fail_async(hop::provisioning::ResultCode code);

    /** Release the pending calls, signal match and timer, then invoke the completion. */
    void release_and_report(std::optional<hop::provisioning::ResultCode> failure);

    sd_bus* m_bus;
    sd_event* m_event;
    /** Object path of the Wi-Fi device. */
    std::string m_device;
    Timeouts m_timeouts;

    /** Recheck the device after the last asynchronous verification read. */
    enum class Phase {
        Activating,
        Recovering,
        Connecting,
        Verifying,
        Rechecking,
        Saving,
        Deleting
    };

    /** All registrations expire together before notifying the caller. */
    struct Operation {
        Phase phase;
        Callbacks callbacks;
        std::string profile;
        std::string active;
        ConnectionUuid uuid{};
        std::string ssid;
        std::string ipv4;
        std::optional<hop::provisioning::ResultCode> cleanup;
        event::BusSlot call;
        event::BusSlot state_match;
        event::Source timer;
        event::Source secrets_timer;
    };
    std::optional<Operation> m_operation;
};

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_NETWORK_MANAGER_HPP
