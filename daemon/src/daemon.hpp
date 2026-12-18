#ifndef HOP_DAEMON_SRC_DAEMON_HPP
#define HOP_DAEMON_SRC_DAEMON_HPP

#include "provisioning_state_machine.hpp"
#include "wifi_activation.hpp"
#include <memory>

namespace hop::daemon {

/** Queue an outbound message for the authenticated connection. */
class ReplyQueue {
  public:
    virtual ~ReplyQueue() = default;

    /** Queue a protocol message for delivery to the configurator. */
    virtual void enqueue(provisioning::Message reply) = 0;
};

/** Coordinate provisioning attempts across BLE connections. */
class Daemon {
  public:
    /** Take ownership of the Wi-Fi adapter and its pending callbacks. */
    explicit Daemon(std::unique_ptr<WifiActivation> wifi) noexcept;
    ~Daemon() = default;

    Daemon(const Daemon&) = delete;
    Daemon& operator=(const Daemon&) = delete;

    /**
     * Process an authenticated configuration request.
     *
     * @param request Network settings and attempt ID.
     * @param replies Queue owned by the originating BLE connection.
     */
    void process_configure(provisioning::Configure request,
                           const std::shared_ptr<ReplyQueue>& replies);

    /** Queue the saved outcome on the connection that requested it. */
    void process_get_result(provisioning::GetResult query, ReplyQueue& replies) const;

  private:
    ProvisioningStateMachine m_provisioning;
    // Destroy the adapter and cancel its callbacks before destroying attempt state.
    std::unique_ptr<WifiActivation> m_wifi;
};

} // namespace hop::daemon

#endif // HOP_DAEMON_SRC_DAEMON_HPP
