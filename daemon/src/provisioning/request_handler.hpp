#ifndef HOP_DAEMON_SRC_PROVISIONING_REQUEST_HANDLER_HPP
#define HOP_DAEMON_SRC_PROVISIONING_REQUEST_HANDLER_HPP

#include "hop/provisioning/messages.hpp"
#include "provisioning/session.hpp"
#include <memory>

namespace hop::daemon::provisioning {

/**
 * Handles the requests that arrive over a configurator session. The connection depends only on
 * this interface, so its tests can record requests without running the controller.
 */
class RequestHandler {
  public:
    /** Release the handler through this interface. */
    virtual ~RequestHandler() = default;

    /** Handle a request to join a network. The credentials are valid only during this call. */
    virtual void handle_configure(const hop::provisioning::Configure& request,
                                  std::weak_ptr<Session> session) = 0;

    /** Handle a question about the current attempt. GetStatus carries nothing to pass on. */
    virtual void handle_get_status(std::weak_ptr<Session> session) = 0;

    /** Handle the configurator's confirmation that it received a successful result. */
    virtual void handle_acknowledge(hop::provisioning::Acknowledge ack,
                                    std::weak_ptr<Session> session) = 0;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_REQUEST_HANDLER_HPP
