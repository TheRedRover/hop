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
 * Implementations invoke the completion of each sent request once, on the daemon event loop,
 * and never before start() or find_outcome() returns. Destroying the adapter cancels pending
 * completions.
 */
class Activation {
  public:
    /** Receives std::nullopt on success or the failure reason. */
    using Completion = std::function<void(std::optional<hop::provisioning::ResultCode> failure)>;

    virtual ~Activation() = default;

    /**
     * Create a profile with the activation's profile UUID and connect to the network.
     *
     * @param credentials Settings the adapter owns and erases when it no longer needs them.
     * @return False if the request could not be sent. Its completion is then never invoked.
     */
    [[nodiscard]]
    virtual bool start(ActivationId activation, hop::wifi::WifiCredentials credentials,
                       Completion completion) = 0;

    /**
     * Report the outcome of a connection that a daemon restart interrupted, waiting for it if
     * the connection is still in progress. Nothing is started again.
     *
     * A missing profile means the connection never started or did not survive a reboot, and
     * the outcome is Interrupted.
     */
    virtual void find_outcome(ActivationId activation, Completion completion) = 0;
};

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_ACTIVATION_HPP
