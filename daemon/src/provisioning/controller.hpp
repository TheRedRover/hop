#ifndef HOP_DAEMON_SRC_PROVISIONING_CONTROLLER_HPP
#define HOP_DAEMON_SRC_PROVISIONING_CONTROLLER_HPP

#include "hop/provisioning/codes.hpp"
#include "hop/provisioning/messages.hpp"
#include "provisioning/request_handler.hpp"
#include "provisioning/service.hpp"
#include "provisioning/session.hpp"
#include "provisioning/state_machine.hpp"
#include "wifi/wifi_connector.hpp"
#include <memory>
#include <optional>
#include <string_view>

namespace hop::daemon::provisioning {

/**
 * Executes what the state machine decides: sends replies, starts Wi-Fi and ends setup.
 *
 * Requests come from configurator sessions, and the Wi-Fi outcome comes from the adapter.
 * Sessions are held weakly, so a closed connection simply misses its reply. The final Result
 * goes to the latest session told to wait for it, and any session can still ask GetResult.
 */
class Controller final : public RequestHandler {
  public:
    /** Take the Wi-Fi adapter and borrow the service that ends setup. */
    Controller(std::unique_ptr<wifi::WifiConnector> wifi, Service& service);

    Controller(const Controller&)            = delete;
    Controller& operator=(const Controller&) = delete;

    /** Reply Accepted and then start Wi-Fi, or reject the request. */
    void handle_configure(const hop::provisioning::Configure& request,
                          std::weak_ptr<Session> session) override;

    /** Reply with progress, a result or an error. Progress also sends this session the result. */
    void handle_get_result(hop::provisioning::GetResult query,
                           std::weak_ptr<Session> session) override;

    /** End setup if the acknowledgement matches the successful attempt. */
    void handle_acknowledge(hop::provisioning::Acknowledge ack,
                            std::weak_ptr<Session> session) override;

  private:
    /** Return true while setup runs and the session still exists. */
    [[nodiscard]]
    bool accept_request_from(const std::weak_ptr<Session>& session) const;

    /** Record the Wi-Fi outcome, even if the waiting session has closed. */
    void on_wifi_finished(hop::provisioning::AttemptId id,
                          std::optional<hop::provisioning::ResultCode> failure);

    /**
     * Send the reply of a decision, then do its effect.
     *
     * @param decision What the state machine decided.
     * @param recipient The session to reply to.
     * @param request The Configure that may start Wi-Fi, or nullptr for any other event.
     */
    void execute(const Decision& decision, const std::weak_ptr<Session>& recipient,
                 const hop::provisioning::Configure* request);

    /** Send a reply. The recipient of Accepted or Progress also gets the final Result. */
    void send_reply(const hop::provisioning::Reply& reply, const std::weak_ptr<Session>& recipient);

    /** Start Wi-Fi without keeping the credentials. */
    void start_wifi(const hop::provisioning::Configure& request);

    /** Log a change of state, if the last event caused one. */
    void log_state_change(const State& before) const;

    /** Stop taking requests and end setup successfully. */
    void complete_setup();

    /** Stop taking requests and end setup with a failure. */
    void finish_with_failure(std::string_view reason);

    Service& m_service;
    StateMachine m_machine;
    bool m_setup_running = true;

    // The latest session waiting for the result. It may have closed since.
    std::weak_ptr<Session> m_waiter;

    // Keep it last. Members are destroyed in reverse order, so it goes first. Its pending
    // callbacks capture `this` and call on_wifi_finished(), which uses m_machine and m_waiter.
    // Destroying it first cancels those callbacks while the members still exist.
    std::unique_ptr<wifi::WifiConnector> m_wifi;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_CONTROLLER_HPP
