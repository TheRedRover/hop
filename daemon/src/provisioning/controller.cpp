#include "provisioning/controller.hpp"
#include "hop/detail/overloaded.hpp"
#include "hop/log/log.hpp"
#include "provisioning/describe.hpp"
#include <string>
#include <utility>
#include <uuid/uuid.h>

namespace hop::daemon::provisioning {

wifi::ConnectionUuid generate_profile_uuid() {
    wifi::ConnectionUuid uuid{};
    uuid_generate_random(uuid.data());
    return uuid;
}

Controller::Controller(std::unique_ptr<wifi::Activation> wifi, storage::Store& store,
                       Service& service, UuidGenerator new_uuid)
    : m_store(store), m_service(service), m_new_uuid(std::move(new_uuid)), m_wifi(std::move(wifi)) {
}

StartupResult Controller::start() {
    const auto saved = m_store.load();
    if (!saved) {
        log::message(LOG_ERR, "Cannot load the provisioning state");
        return StartupResult::StorageError;
    }

    log::message(LOG_INFO, "Loaded state: ", describe(*saved));
    m_machine = StateMachine(*saved);

    if (std::holds_alternative<CompletedState>(*saved)) {
        return StartupResult::AlreadyCompleted;
    }

    m_setup_running = true;
    run_actions(m_machine.on_startup());
    return StartupResult::RunSetup;
}

void Controller::handle_configure(hop::provisioning::Configure request,
                                  std::weak_ptr<Session> session) {
    const bool valid = request.is_valid();
    log::message(LOG_DEBUG, "Event: Configure ",
                 std::to_string(request.attempt_id) +
                     (valid ? ", credentials valid" : ", credentials invalid"));

    if (!accept_request_from(session)) {
        return;
    }

    const ConfigureRequest event{{request.attempt_id, m_new_uuid()}, valid};
    const Transition transition = m_machine.on_configure(event);
    apply_transition(transition, session, std::move(request.credentials));
}

void Controller::handle_get_result(hop::provisioning::GetResult query,
                                   std::weak_ptr<Session> session) {
    log::message(LOG_DEBUG, "Event: GetResult ", std::to_string(query.attempt_id));

    if (!accept_request_from(session)) {
        return;
    }

    run_actions(m_machine.on_get_result(query.attempt_id), session);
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

void Controller::on_wifi_finished(const wifi::ActivationId& activation,
                                  std::optional<hop::provisioning::ResultCode> failure) {
    log::message(LOG_DEBUG, "Event: Wi-Fi finished ",
                 std::to_string(activation.attempt_id) + ' ' +
                     std::string(failure ? to_string(*failure) : "success"));

    if (!m_setup_running) {
        return;
    }

    const Transition transition = m_machine.on_wifi_finished(activation, failure);
    apply_transition(transition, m_waiter);
}

void Controller::apply_transition(const Transition& transition, std::weak_ptr<Session> recipient,
                                  std::optional<hop::wifi::WifiCredentials> credentials) {
    if (transition.next_state) {
        const std::string change =
            describe(m_machine.state()) + " -> " + describe(*transition.next_state);

        if (!m_store.save(*transition.next_state)) {
            log::message(LOG_ERR, "Cannot save the state: ", change);
            run_actions(transition.if_save_fails, recipient);
            return;
        }

        m_machine.enter(*transition.next_state);
        log::message(LOG_INFO, "State: ", change);
    }

    run_actions(transition.actions, recipient, std::move(credentials));
}

void Controller::run_actions(const Actions& actions, std::weak_ptr<Session> recipient,
                             std::optional<hop::wifi::WifiCredentials> credentials) {
    for (const auto& action : actions) {
        if (!m_setup_running) {
            return;
        }

        log::message(LOG_DEBUG, "Action: ", describe(action));

        // Run the handler for the action chosen by the state machine.
        std::visit(detail::Overloaded{
                       [&](const SendToConfigurator& send) {
                           if (std::holds_alternative<hop::provisioning::Accepted>(send.message) ||
                               std::holds_alternative<hop::provisioning::Progress>(send.message)) {
                               m_waiter = recipient;
                           }

                           if (const auto session = recipient.lock()) {
                               session->send(send.message);
                           }
                       },
                       [&](const StartWifi& start) { start_wifi(start.activation, credentials); },
                       [&](const FindWifiOutcome& find) { recover_wifi(find); },
                       [&](const FinishWithSuccess&) {
                           m_setup_running = false;
                           m_service.finish_with_success();
                       },
                       [&](const FinishWithFailure&) {
                           finish_with_failure("Stopped: the Wi-Fi outcome needs recovery");
                       },
                   },
                   action);
    }
}

void Controller::start_wifi(wifi::ActivationId activation,
                            std::optional<hop::wifi::WifiCredentials>& credentials) {
    if (!credentials) {
        finish_with_failure("Cannot start Wi-Fi: no credentials");
        return;
    }

    auto settings = std::exchange(credentials, std::nullopt);

    // An unsent request has no callback. Starting already holds the UUID, so recovery
    // can report the attempt as interrupted if NetworkManager never created the profile.
    if (!m_wifi->start_async(activation, std::move(*settings), make_wifi_callbacks(activation))) {
        finish_with_failure("Cannot send the Wi-Fi request");
    }
}

void Controller::recover_wifi(const FindWifiOutcome& find) {
    // Without a lookup there is no reliable outcome to send. Stop so systemd can retry
    // from the saved UUID instead of leaving the configurator waiting indefinitely.
    if (!m_wifi->find_outcome_async(find.activation, make_wifi_callbacks(find.activation),
                                    find.cleanup)) {
        finish_with_failure("Cannot find the Wi-Fi outcome");
    }
}

void Controller::finish_with_failure(std::string_view reason) {
    log::message(LOG_ERR, reason);
    m_setup_running = false;
    m_service.finish_with_failure();
}

wifi::Activation::Callbacks Controller::make_wifi_callbacks(const wifi::ActivationId& activation) {
    return {
        [this, activation](auto failure) { on_wifi_finished(activation, failure); },
        [this, activation] {
            if (m_setup_running) {
                apply_transition(m_machine.on_wifi_unresolved(activation), {});
            }
        },
        [this, activation](auto code) {
            if (m_setup_running) {
                apply_transition(m_machine.on_cleanup_started(activation, code), {});
            }
        },
    };
}

} // namespace hop::daemon::provisioning
