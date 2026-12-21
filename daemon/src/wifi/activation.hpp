#ifndef HOP_DAEMON_SRC_WIFI_ACTIVATION_HPP
#define HOP_DAEMON_SRC_WIFI_ACTIVATION_HPP

#include "hop/provisioning/result_code.hpp"
#include "hop/wifi/credentials.hpp"
#include <functional>
#include <optional>

namespace hop::daemon::wifi {

/** Start Wi-Fi asynchronously. Destroying the adapter cancels pending callbacks. */
class Activation {
  public:
    /** Receives std::nullopt on success or the failure reason. */
    using Completion = std::function<void(std::optional<hop::provisioning::ResultCode> failure)>;

    /** Exactly one callback runs for a started attempt unless the adapter is destroyed. */
    struct Callbacks {
        Completion complete;
        std::function<void()> unresolved;
    };

    /** Cancel outstanding callbacks when the adapter is destroyed. */
    virtual ~Activation() = default;

    /**
     * Start an asynchronous Wi-Fi connection with a new profile.
     *
     * @param credentials Borrowed until start_async() returns.
     * @param callbacks The event loop calls complete with the result or unresolved if unknown.
     * @return True if a callback is pending after this call returns. False means neither will run.
     */
    [[nodiscard]]
    virtual bool start_async(const hop::wifi::WifiCredentials& credentials,
                             Callbacks callbacks) = 0;
};

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_ACTIVATION_HPP
