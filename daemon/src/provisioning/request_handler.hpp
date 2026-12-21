#ifndef HOP_DAEMON_SRC_PROVISIONING_REQUEST_HANDLER_HPP
#define HOP_DAEMON_SRC_PROVISIONING_REQUEST_HANDLER_HPP

#include "hop/provisioning/message_codec.hpp"
#include "provisioning/session.hpp"
#include <memory>

namespace hop::daemon::provisioning {

/** Handles the requests that a configurator sends. */
class RequestHandler {
  public:
    /** Allow the owner to release the concrete handler through this interface. */
    virtual ~RequestHandler() = default;

    /** Start Wi-Fi asynchronously if accepted. The request is valid only during this call. */
    virtual void handle_configure(const hop::provisioning::Configure& request,
                                  std::weak_ptr<Session> session) = 0;

    /** Handle a query for progress or the outcome of an earlier attempt. */
    virtual void handle_get_result(hop::provisioning::GetResult query,
                                   std::weak_ptr<Session> session) = 0;

    /** Handle the configurator's acknowledgement of a successful result. */
    virtual void handle_acknowledge(hop::provisioning::Acknowledge ack,
                                    std::weak_ptr<Session> session) = 0;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_REQUEST_HANDLER_HPP
