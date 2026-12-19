#ifndef HOP_DAEMON_SRC_PROVISIONING_SESSION_HPP
#define HOP_DAEMON_SRC_PROVISIONING_SESSION_HPP

#include "hop/provisioning/message_codec.hpp"

namespace hop::daemon::provisioning {

/** An authenticated session that can carry replies to the configurator. */
class Session {
  public:
    virtual ~Session() = default;

    /** Queue a reply for delivery on the daemon event loop. */
    virtual void send(hop::provisioning::Message reply) = 0;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_SESSION_HPP
