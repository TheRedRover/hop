#ifndef HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_CLIENT_HPP
#define HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_CLIENT_HPP

#include "hop/configurator/transport.hpp"
#include "hop/provisioning/message_codec.hpp"
#include <chrono>
#include <memory>
#include <optional>

namespace hop::configurator {

/** Exchanges provisioning messages with one device over any transport. */
class Client {
  public:
    explicit Client(std::unique_ptr<Transport> transport);

    /**
     * Send one request: Configure, GetResult or Acknowledge.
     *
     * @return 0, -EINVAL for invalid Wi-Fi settings, or the transport error.
     */
    [[nodiscard]]
    int send(const provisioning::Request& request);

    /**
     * Wait for one reply and reject replies for another attempt.
     *
     * @param error Set to -EBADMSG for a packet that is not a valid reply, or to the transport
     *              error.
     */
    [[nodiscard]]
    std::optional<provisioning::Reply> receive(provisioning::AttemptId expected,
                                               std::chrono::milliseconds timeout, int& error);

  private:
    std::unique_ptr<Transport> m_transport;
};

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_CLIENT_HPP
