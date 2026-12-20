#ifndef HOP_DAEMON_SRC_WIFI_ACTIVATION_HPP
#define HOP_DAEMON_SRC_WIFI_ACTIVATION_HPP

#include "hop/provisioning/result_code.hpp"
#include "hop/wifi/credentials.hpp"
#include "wifi/activation_id.hpp"
#include <functional>
#include <optional>

namespace hop::daemon::wifi {

/**
 * Connect to a Wi-Fi network and report the outcome asynchronously.
 *
 * Both calls only send a request to NetworkManager. The outcome arrives later on the daemon
 * event loop: a terminal callback for each sent request is invoked once, never before start_async()
 * or find_outcome_async() returns. Destroying the adapter cancels pending completions.
 */
class Activation {
  public:
    /** Receives std::nullopt on success or the failure reason. */
    using Completion = std::function<void(std::optional<hop::provisioning::ResultCode> failure)>;

    /** Exactly one terminal callback runs, either complete or unresolved. */
    struct Callbacks {
        Completion complete;
        std::function<void()> unresolved;
        /** Notify the owner before the first deletion so a restart can resume cleanup. */
        std::function<void(hop::provisioning::ResultCode)> cleanup_started = {};
    };

    virtual ~Activation() = default;

    /**
     * Create a profile with the activation's profile UUID and connect to the network.
     *
     * @param credentials Settings the adapter takes over.
     * @return False if the request could not be sent. Its completion is then never invoked.
     */
    [[nodiscard]]
    virtual bool start_async(ActivationId activation, hop::wifi::WifiCredentials credentials,
                             Callbacks callbacks) = 0;

    /**
     * Report the outcome of a connection that a daemon restart interrupted, waiting for it if
     * the connection is still in progress. Nothing is started again.
     *
     * A missing profile means the connection never started or did not survive a reboot, and
     * the outcome is Interrupted.
     *
     * @param cleanup If present, only remove this candidate and report the saved failure.
     * @return False if the lookup could not be sent. Neither callback is then invoked.
     */
    [[nodiscard]]
    virtual bool find_outcome_async(ActivationId activation, Callbacks callbacks,
                                    std::optional<hop::provisioning::ResultCode> cleanup = {}) = 0;
};

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_ACTIVATION_HPP
