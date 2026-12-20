#ifndef HOP_DAEMON_SRC_WIFI_NETWORK_MANAGER_HPP
#define HOP_DAEMON_SRC_WIFI_NETWORK_MANAGER_HPP

#include "wifi/activation.hpp"
#include <chrono>
#include <memory>
#include <string>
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
     * device.
     */
    static std::unique_ptr<NetworkManager> create(sd_bus* bus, sd_event* event, int& error,
                                                  Timeouts timeouts = {});

    NetworkManager(const NetworkManager&) = delete;
    NetworkManager& operator=(const NetworkManager&) = delete;
    ~NetworkManager() override;

    [[nodiscard]]
    bool start_async(ActivationId activation, hop::wifi::WifiCredentials credentials,
                     Completion completion) override;

    [[nodiscard]]
    bool find_outcome_async(ActivationId activation, Completion completion,
                            LookupFailure on_lookup_failed) override;

  private:
    NetworkManager(sd_bus* bus, sd_event* event, std::string device, Timeouts timeouts);

    /** The reply to AddAndActivateConnection2 from start_async(). */
    static int on_activation_started(sd_bus_message* reply, void* userdata, sd_bus_error* error);

    /** The reply to GetConnectionByUuid from find_outcome_async(). */
    static int on_profile_found(sd_bus_message* reply, void* userdata, sd_bus_error* error);

    /** The device's StateChanged signal, watched while a connection runs. */
    static int on_device_state(sd_bus_message* signal, void* userdata, sd_bus_error* error);

    /** The reply to Delete from fail_async(). */
    static int on_deleted(sd_bus_message* reply, void* userdata, sd_bus_error* error);

    /** The reply to Update2 from save_profile_async(). */
    static int on_saved(sd_bus_message* reply, void* userdata, sd_bus_error* error);

    /** The grace period from start_secrets_timer() ran out. */
    static int on_secrets_timeout(sd_event_source* source, std::uint64_t usec, void* userdata);

    /** The connection timer set by start_async() or find_outcome_async() expired. */
    static int on_timeout(sd_event_source* source, std::uint64_t usec, void* userdata);

    /** Read what the device is doing with the profile found by find_outcome_async(). */
    void check_device(sd_bus_message* reply);

    /** Release the lookup, then invoke the lookup failure instead of the completion. */
    void report_lookup_failure();

    /** Start the grace period for a request for secrets. */
    int start_secrets_timer();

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

    /** The completion of the running connection; empty when none runs. */
    Completion m_completion;
    /** Set while find_outcome_async() waits for the lookup. */
    LookupFailure m_lookup_failed;
    /** Object path of the profile created for the running connection. */
    std::string m_profile;
    /** The failure to report once the profile is deleted. */
    hop::provisioning::ResultCode m_failure = hop::provisioning::ResultCode::AssociationFailed;
    sd_bus_slot* m_call = nullptr;
    sd_bus_slot* m_state_match = nullptr;
    sd_event_source* m_timer = nullptr;
    /** Runs while the device asks for secrets; see on_secrets_timeout(). */
    sd_event_source* m_secrets_timer = nullptr;
};

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_NETWORK_MANAGER_HPP
