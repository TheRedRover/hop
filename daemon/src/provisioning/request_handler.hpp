#ifndef HOP_DAEMON_SRC_PROVISIONING_REQUEST_HANDLER_HPP
#define HOP_DAEMON_SRC_PROVISIONING_REQUEST_HANDLER_HPP

#include "hop/provisioning/message_codec.hpp"
#include "provisioning/session.hpp"
#include <memory>

namespace hop::daemon::provisioning {

/** Handles the requests that a configurator sends. */
class RequestHandler {
  public:
    virtual ~RequestHandler() = default;

    /** Start a Wi-Fi connection. */
    virtual void handle_configure(hop::provisioning::Configure request,
                                  std::weak_ptr<Session> session) = 0;

    /** Report the outcome of an attempt. */
    virtual void handle_get_result(hop::provisioning::GetResult query,
                                   std::weak_ptr<Session> session) = 0;

    /** Confirm that the configurator received the result. */
    virtual void handle_acknowledge(hop::provisioning::Acknowledge ack,
                                    std::weak_ptr<Session> session) = 0;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_REQUEST_HANDLER_HPP
