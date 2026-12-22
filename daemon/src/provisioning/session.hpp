#ifndef HOP_DAEMON_SRC_PROVISIONING_SESSION_HPP
#define HOP_DAEMON_SRC_PROVISIONING_SESSION_HPP

#include "hop/provisioning/messages.hpp"

namespace hop::daemon::provisioning {

/**
 * One authenticated connection to a configurator. A reconnect creates a new session, and only
 * the attempt ID that the configurator asks about links it to the old one.
 */
class Session {
  public:
    /** Release the connection through this interface. */
    virtual ~Session() = default;

    /** Send a reply, or drop it if the connection can no longer carry it. */
    virtual void send(const hop::provisioning::Reply& reply) = 0;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_SESSION_HPP
