#ifndef HOP_DAEMON_SRC_WIFI_ACTIVATION_HPP
#define HOP_DAEMON_SRC_WIFI_ACTIVATION_HPP

#include "hop/provisioning/attempt_id.hpp"
#include "hop/provisioning/message_codec.hpp"
#include "hop/wifi/credentials.hpp"
#include <functional>

namespace hop {

/** Start a Wi-Fi join and report its outcome through the daemon event loop. */
class WifiActivation {
  public:
    /**
     * Notify the daemon event loop when an attempt reaches a terminal result.
     *
     * Implementations must invoke the callback from the event-loop thread.
     * A pending callback may run after the BLE session closes.
     * Implementations must cancel pending callbacks on destruction without invoking them.
     */
    using Completion = std::function<void(provisioning::Result outcome)>;

    virtual ~WifiActivation() = default;

    /**
     * Schedule a join and return before reporting its outcome.
     *
     * @param attempt_id ID to include in the eventual result, including on failure to start.
     * @param credentials Settings owned by the adapter while it needs them.
     * @param completion Event-loop callback that receives the final outcome.
     */
    virtual void start(provisioning::AttemptId attempt_id, wifi::WifiCredentials credentials,
                       Completion completion) = 0;
};

} // namespace hop

#endif // HOP_DAEMON_SRC_WIFI_ACTIVATION_HPP
