#ifndef HOP_DAEMON_SRC_PROVISIONING_SESSION_HPP
#define HOP_DAEMON_SRC_PROVISIONING_SESSION_HPP

#include "hop/provisioning/message_codec.hpp"

namespace hop::daemon {

/** An authenticated session that can carry replies to the configurator. */
class ProvisioningSession {
  public:
    virtual ~ProvisioningSession() = default;

    /** Queue a reply for delivery on the daemon event loop. */
    virtual void send(provisioning::Message reply) = 0;
};

} // namespace hop::daemon

#endif // HOP_DAEMON_SRC_PROVISIONING_SESSION_HPP
