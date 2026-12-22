#include "provisioning/controller.hpp"
#include "hop/log/log.hpp"
#include "hop/provisioning/reply_text.hpp"
#include <string>
#include <utility>
#include <variant>

namespace hop::daemon::provisioning {
namespace {

using hop::provisioning::Accepted;
using hop::provisioning::AttemptId;
using hop::provisioning::Configure;
using hop::provisioning::Progress;
using hop::provisioning::Reply;
using hop::provisioning::ResultCode;

} // namespace

Controller::Controller(std::unique_ptr<wifi::WifiConnector> wifi, Service& service)
    : m_service(service), m_wifi(std::move(wifi)) {}

void Controller::handle_configure(const Configure& request, std::weak_ptr<Session> session) {
    const bool valid = hop::wifi::is_valid_credentials(request.credentials);
    log::message(LOG_DEBUG, "Event: Configure ",
                 std::to_string(request.attempt_id) +
                     (valid ? ", credentials valid" : ", credentials invalid"));

    if (!accept_request_from(session)) {
        return;
    }

    const State before      = m_machine.state();
    const Decision decision = m_machine.on_configure({request.attempt_id, valid});
    log_state_change(before);
    execute(decision, session, &request);
}

void Controller::handle_get_result(hop::provisioning::GetResult query,
                                   std::weak_ptr<Session> session) {
    log::message(LOG_DEBUG, "Event: GetResult ", std::to_string(query.attempt_id));

    if (!accept_request_from(session)) {
        return;
    }

    send_reply(m_machine.on_get_result(query.attempt_id), session);
}

void Controller::handle_acknowledge(hop::provisioning::Acknowledge ack,
                                    std::weak_ptr<Session> session) {
    log::message(LOG_DEBUG, "Event: Acknowledge ", std::to_string(ack.attempt_id));

    if (!accept_request_from(session)) {
        return;
    }

    execute(m_machine.on_acknowledge(ack.attempt_id), session, nullptr);
}

bool Controller::accept_request_from(const std::weak_ptr<Session>& session) const {
    if (!m_setup_running) {
        log::message(LOG_DEBUG, "Dropped the request: setup is not running");
        return false;
    }

    if (session.expired()) {
        log::message(LOG_DEBUG, "Dropped the request: the session has closed");
        return false;
    }

    return true;
}

void Controller::on_wifi_finished(AttemptId id, std::optional<ResultCode> failure) {
    std::string outcome = "success";
    if (failure.has_value()) {
        outcome = hop::provisioning::to_string(*failure);
    }

    log::message(LOG_DEBUG, "Event: Wi-Fi finished ", std::to_string(id) + ' ' + outcome);

    const State before      = m_machine.state();
    const Decision decision = m_machine.on_wifi_finished(id, failure);
    log_state_change(before);
    execute(decision, m_waiter, nullptr);
}

void Controller::execute(const Decision& decision, const std::weak_ptr<Session>& recipient,
                         const Configure* request) {
    if (decision.reply.has_value()) {
        send_reply(*decision.reply, recipient);
    }

    switch (decision.effect) {
        case Effect::None:
            return;
        case Effect::StartWifi:
            // Only Configure leads here, and it always passes its request.
            if (request == nullptr) {
                finish_with_failure("Cannot start Wi-Fi: no Configure request");
                return;
            }

            start_wifi(*request);
            return;
        case Effect::CompleteSetup:
            complete_setup();
            return;
    }
}

void Controller::send_reply(const Reply& reply, const std::weak_ptr<Session>& recipient) {
    log::message(LOG_DEBUG, "Action: send ", hop::provisioning::to_string(reply));

    // Accepted and Progress promise a Result later, so remember who is waiting for it.
    if (std::holds_alternative<Accepted>(reply) || std::holds_alternative<Progress>(reply)) {
        m_waiter = recipient;
    }

    if (const std::shared_ptr<Session> session = recipient.lock()) {
        session->send(reply);
    }
}

void Controller::start_wifi(const Configure& request) {
    const AttemptId id = request.attempt_id;
    log::message(LOG_DEBUG, "Action: start Wi-Fi ", std::to_string(id));

    // The adapter runs exactly one of them, and no other attempt can start before it does.
    wifi::WifiConnector::Callbacks callbacks{
        [this, id](std::optional<ResultCode> failure) { on_wifi_finished(id, failure); },
        [this] { finish_with_failure("Cannot determine the Wi-Fi outcome"); },
    };

    if (!m_wifi->connect_async(request.credentials, std::move(callbacks))) {
        finish_with_failure("Cannot send the Wi-Fi request");
    }
}

void Controller::log_state_change(const State& before) const {
    if (m_machine.state() == before) {
        return;
    }

    log::message(LOG_INFO, "State: ", to_string(before) + " -> " + to_string(m_machine.state()));
}

void Controller::complete_setup() {
    log::message(LOG_DEBUG, "Action: complete setup");
    m_setup_running = false;
    m_service.complete_setup();
}

void Controller::finish_with_failure(std::string_view reason) {
    log::message(LOG_ERR, reason);
    m_setup_running = false;
    m_service.finish_with_failure();
}

} // namespace hop::daemon::provisioning
