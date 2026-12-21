#ifndef HOP_DAEMON_SRC_PROVISIONING_SESSION_HPP
#define HOP_DAEMON_SRC_PROVISIONING_SESSION_HPP

#include "hop/provisioning/message_codec.hpp"

namespace hop::daemon::provisioning {

/** An authenticated session that can carry replies to the configurator. */
class Session {
  public:
    /** Release the transport resources owned by the session. */
    virtual ~Session() = default;

    /** Send a reply to the configurator, or drop it if the session can no longer carry it. */
    virtual void send(hop::provisioning::Reply reply) = 0;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_SESSION_HPP
