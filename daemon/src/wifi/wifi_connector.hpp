#ifndef HOP_DAEMON_SRC_WIFI_WIFI_CONNECTOR_HPP
#define HOP_DAEMON_SRC_WIFI_WIFI_CONNECTOR_HPP

#include "hop/provisioning/codes.hpp"
#include "hop/wifi/credentials.hpp"
#include <functional>
#include <optional>

namespace hop::daemon::wifi {

/** Connects to Wi-Fi in the background: NetworkManager in hopd, a fake in tests. */
class WifiConnector {
  public:
    /** Receives std::nullopt on success, or why the connection failed. */
    using Completion = std::function<void(std::optional<hop::provisioning::ResultCode> failure)>;

    /**
     * The two ways an attempt can end. Exactly one of them runs for each started attempt,
     * unless the connector is destroyed first.
     */
    struct Callbacks {
        Completion complete;              ///< The outcome is known.
        std::function<void()> unresolved; ///< The outcome cannot be known.
    };

    /** Cancel the pending attempt without running either callback. */
    virtual ~WifiConnector() = default;

    /**
     * Start connecting to the network.
     *
     * @param credentials The network to join. They are read only during this call.
     * @param callbacks Run later from the event loop with the outcome, never during this call.
     * @return True if one callback will run, false if the request could not even be sent.
     */
    [[nodiscard]]
    virtual bool connect_async(const hop::wifi::WifiCredentials& credentials,
                               Callbacks callbacks) = 0;
};

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_WIFI_CONNECTOR_HPP
