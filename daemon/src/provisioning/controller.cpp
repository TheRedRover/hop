#include "provisioning/controller.hpp"
#include "hop/log/log.hpp"
#include "provisioning/describe.hpp"
#include <string>
#include <utility>
#include <variant>

namespace hop::daemon::provisioning {

Controller::Controller(std::unique_ptr<wifi::Activation> wifi, Service& service)
    : m_service(service), m_wifi(std::move(wifi)) {}

void Controller::handle_configure(const hop::provisioning::Configure& request,
                                  std::weak_ptr<Session> session) {
    const bool valid = request.is_valid();
    log::message(LOG_DEBUG, "Event: Configure ",
                 std::to_string(request.attempt_id) +
                     (valid ? ", credentials valid" : ", credentials invalid"));

    if (!accept_request_from(session)) {
        return;
    }

    const Transition transition = m_machine.on_configure({request.attempt_id, valid});
    apply_transition(transition, session, &request);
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

    const Transition transition = m_machine.on_acknowledge(ack.attempt_id);
    apply_transition(transition, session);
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

bool Controller::accept_wifi_callback(std::uint64_t generation) {
    if (!m_setup_running || generation != m_wifi_generation) {
        return false;
    }

    ++m_wifi_generation;
    return true;
}

void Controller::on_wifi_finished(hop::provisioning::AttemptId id,
                                  std::optional<hop::provisioning::ResultCode> failure) {
    log::message(LOG_DEBUG, "Event: Wi-Fi finished ",
                 std::to_string(id) + ' ' + std::string(failure ? to_string(*failure) : "success"));

    const Transition transition = m_machine.on_wifi_finished(id, failure);
    apply_transition(transition, m_waiter);
}

void Controller::apply_transition(const Transition& transition, std::weak_ptr<Session> recipient,
                                  const hop::provisioning::Configure* request) {
    if (transition.next_state) {
        const std::string change =
            describe(m_machine.state()) + " -> " + describe(*transition.next_state);

        m_machine.enter(*transition.next_state);
        log::message(LOG_INFO, "State: ", change);
    }

    if (transition.reply) {
        send_reply(*transition.reply, recipient);
    }

    if (!m_setup_running) {
        return;
    }

    switch (transition.effect) {
        case Effect::None:
            return;
        case Effect::StartWifi:
            if (!request) {
                finish_with_failure("Cannot start Wi-Fi: no Configure request");
                return;
            }

            start_wifi_async(*request);
            return;
        case Effect::CompleteSetup:
            log::message(LOG_DEBUG, "Action: complete setup");
            m_setup_running = false;
            m_service.complete_setup();
            return;
    }
}

void Controller::send_reply(const hop::provisioning::Reply& reply,
                            std::weak_ptr<Session> recipient) {
    log::message(LOG_DEBUG, "Action: send ", describe(reply));
    if (std::holds_alternative<hop::provisioning::Accepted>(reply) ||
        std::holds_alternative<hop::provisioning::Progress>(reply)) {
        m_waiter = recipient;
    }

    if (const auto session = recipient.lock()) {
        session->send(reply);
    }
}

void Controller::start_wifi_async(const hop::provisioning::Configure& request) {
    const auto id = request.attempt_id;
    log::message(LOG_DEBUG, "Action: start Wi-Fi ", std::to_string(id));

    const auto generation = m_wifi_generation;
    wifi::Activation::Callbacks callbacks{
        [this, id, generation](auto failure) {
            if (accept_wifi_callback(generation)) {
                on_wifi_finished(id, failure);
            }
        },
        [this, generation] {
            if (accept_wifi_callback(generation)) {
                finish_with_failure("Cannot determine the Wi-Fi outcome");
            }
        },
    };

    if (!m_wifi->start_async(request.credentials, std::move(callbacks))) {
        finish_with_failure("Cannot send the Wi-Fi request");
    }
}

void Controller::finish_with_failure(std::string_view reason) {
    log::message(LOG_ERR, reason);
    m_setup_running = false;
    m_service.finish_with_failure();
}

} // namespace hop::daemon::provisioning
