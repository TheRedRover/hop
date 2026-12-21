#ifndef HOP_DAEMON_SRC_PROVISIONING_CONTROLLER_HPP
#define HOP_DAEMON_SRC_PROVISIONING_CONTROLLER_HPP

#include "provisioning/request_handler.hpp"
#include "provisioning/service.hpp"
#include "provisioning/session.hpp"
#include "provisioning/state_machine.hpp"
#include "wifi/activation.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace hop::daemon::provisioning {

/** Apply state machine decisions to the Wi-Fi adapter, configurator session and service. */
class Controller final : public RequestHandler {
  public:
    /** Take ownership of the Wi-Fi adapter and borrow the service that stops setup. */
    Controller(std::unique_ptr<wifi::Activation> wifi, Service& service);

    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;

    /** Send Accepted before starting Wi-Fi asynchronously, or reject the request. */
    void handle_configure(const hop::provisioning::Configure& request,
                          std::weak_ptr<Session> session) override;

    /** Send progress, a result or an error. A progress reply subscribes this session. */
    void handle_get_result(hop::provisioning::GetResult query,
                           std::weak_ptr<Session> session) override;

    /** Close setup only for an acknowledgement of the successful attempt. */
    void handle_acknowledge(hop::provisioning::Acknowledge ack,
                            std::weak_ptr<Session> session) override;

  private:
    /** Return true if setup is running and the session object still exists. */
    [[nodiscard]]
    bool accept_request_from(const std::weak_ptr<Session>& session) const;

    /** Return true for the first callback of the current attempt while setup is running. */
    [[nodiscard]]
    bool accept_wifi_callback(std::uint64_t generation);

    /** Apply the Wi-Fi outcome even if the waiting session has disconnected. */
    void on_wifi_finished(hop::provisioning::AttemptId id,
                          std::optional<hop::provisioning::ResultCode> failure);

    /** Apply the state change and reply before starting Wi-Fi asynchronously or closing setup. */
    void apply_transition(const Transition& transition, std::weak_ptr<Session> recipient,
                          const hop::provisioning::Configure* request = nullptr);

    /** Send the reply and remember the recipient of Accepted or Progress for the final result. */
    void send_reply(const hop::provisioning::Reply& reply, std::weak_ptr<Session> recipient);

    /** Start Wi-Fi asynchronously without retaining the request credentials. */
    void start_wifi_async(const hop::provisioning::Configure& request);

    /** Stop accepting requests and ask the service to exit with a failure status. */
    void finish_with_failure(std::string_view reason);

    Service& m_service;
    StateMachine m_machine;
    bool m_setup_running = true;
    /** A client can reuse an earlier attempt ID, so callbacks need a local sequence number. */
    std::uint64_t m_wifi_generation = 0;

    /** The most recent session waiting for this attempt, without extending its lifetime. */
    std::weak_ptr<Session> m_waiter;

    // Declared last so it is destroyed first and cancels callbacks into this object.
    std::unique_ptr<wifi::Activation> m_wifi;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_CONTROLLER_HPP
