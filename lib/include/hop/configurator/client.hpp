#ifndef HOP_LIB_INCLUDE_HOP_CONFIGURATOR_CLIENT_HPP
#define HOP_LIB_INCLUDE_HOP_CONFIGURATOR_CLIENT_HPP

#include "hop/configurator/transport.hpp"
#include "hop/provisioning/messages.hpp"
#include <chrono>
#include <memory>
#include <optional>

namespace hop::configurator {

/** Exchanges provisioning messages with one device, one message per packet. */
class Client {
  public:
    /** Take the transport that carries every request and reply. */
    explicit Client(std::unique_ptr<Transport> transport);

    /**
     * Send one request: Configure, GetStatus or Acknowledge.
     *
     * @return 0, -EINVAL for invalid Wi-Fi credentials, or the transport error.
     */
    [[nodiscard]]
    int send(const hop::provisioning::Request& request);

    /**
     * Wait for one reply about the given attempt.
     *
     * @param expected The attempt ID that the reply must carry.
     * @param timeout The longest wait.
     * @param error Zero on success, -EBADMSG for a packet that is not a reply or a reply about
     *              another attempt, or the transport error.
     * @return The reply, or std::nullopt if error is set.
     */
    [[nodiscard]]
    std::optional<hop::provisioning::Reply> receive(hop::provisioning::AttemptId expected,
                                                    std::chrono::milliseconds timeout, int& error);

  private:
    std::unique_ptr<Transport> m_transport;
};

} // namespace hop::configurator

#endif // HOP_LIB_INCLUDE_HOP_CONFIGURATOR_CLIENT_HPP
