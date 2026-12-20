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
    const Actions actions = m_machine.on_startup();
    std::optional<hop::wifi::WifiCredentials> no_credentials;
    run_actions(actions, no_credentials);
    return StartupResult::RunSetup;
}

void Controller::handle_configure(hop::provisioning::Configure request,
                                  std::weak_ptr<Session> session) {
    // Never log the credentials themselves.
    log::message(LOG_DEBUG, "Event: Configure ",
                 std::to_string(request.attempt_id) +
                     (request.is_valid() ? ", credentials valid" : ", credentials invalid"));

    if (!accept_request_from(session)) {
        return;
    }

    const ConfigureRequest event{{request.attempt_id, m_new_uuid()}, request.is_valid()};
    const Transition transition = m_machine.on_configure(event);
    apply_transition(transition, std::move(request.credentials));
}

void Controller::handle_get_result(hop::provisioning::GetResult query,
                                   std::weak_ptr<Session> session) {
    log::message(LOG_DEBUG, "Event: GetResult ", std::to_string(query.attempt_id));

    if (!accept_request_from(session)) {
        return;
    }

    const Actions actions = m_machine.on_get_result(query.attempt_id);
    std::optional<hop::wifi::WifiCredentials> no_credentials;
    run_actions(actions, no_credentials);
}

void Controller::handle_acknowledge(hop::provisioning::Acknowledge ack,
                                    std::weak_ptr<Session> session) {
    log::message(LOG_DEBUG, "Event: Acknowledge ", std::to_string(ack.attempt_id));

    if (!accept_request_from(session)) {
        return;
    }

    const Transition transition = m_machine.on_acknowledge(ack.attempt_id);
    apply_transition(transition);
}

bool Controller::accept_request_from(const std::weak_ptr<Session>& session) {
    if (!m_setup_running) {
        log::message(LOG_DEBUG, "Dropped the request: setup is not running");
        return false;
    }

    if (session.expired()) {
        log::message(LOG_DEBUG, "Dropped the request: the session has closed");
        return false;
    }

    m_session = session;
    return true;
}

void Controller::handle_wifi_finished(const wifi::ActivationId& activation,
                                      std::optional<hop::provisioning::ResultCode> failure) {
    log::message(LOG_DEBUG, "Event: Wi-Fi finished ",
                 std::to_string(activation.attempt_id) + ' ' +
                     std::string(failure ? to_string(*failure) : "success"));

    if (!m_setup_running) {
        return;
    }

    const Transition transition = m_machine.on_wifi_finished(activation, failure);
    apply_transition(transition);
}

void Controller::apply_transition(const Transition& transition,
                                  std::optional<hop::wifi::WifiCredentials> credentials) {
    if (transition.next_state) {
        const std::string change =
            describe(m_machine.state()) + " -> " + describe(*transition.next_state);

        if (!m_store.save(*transition.next_state)) {
            log::message(LOG_ERR, "Cannot save the state: ", change);
            run_actions(transition.if_save_fails, credentials);
            return;
        }

        m_machine.enter(*transition.next_state);
        log::message(LOG_INFO, "State: ", change);
    }

    run_actions(transition.actions, credentials);

    // Unused credentials are destroyed here, when the request ends.
}

void Controller::run_actions(const Actions& actions,
                             std::optional<hop::wifi::WifiCredentials>& credentials) {
    for (const auto& action : actions) {
        if (!m_setup_running) {
            return;
        }

        log::message(LOG_DEBUG, "Action: ", describe(action));

        // Carry out the action by its type.
        std::visit(
            detail::Overloaded{
                [&](const SendToConfigurator& send) {
                    if (const auto session = m_session.lock()) {
                        session->send(send.message);
                    }
                },
                [&](const StartWifi& start) {
                    // The machine requests StartWifi only for a Configure request.
                    if (!credentials) {
                        log::message(LOG_ERR, "Cannot start Wi-Fi: no credentials");
                        m_setup_running = false;
                        m_service.finish_with_failure();
                        return;
                    }

                    auto settings = std::move(*credentials);
                    credentials.reset();

                    // No completion will come for an unsent request. Starting is saved,
                    // so recovery after the restart reports the attempt.
                    const auto completion = make_wifi_callback(start.activation);
                    if (!m_wifi->start_async(start.activation, std::move(settings), completion)) {
                        log::message(LOG_ERR, "Cannot send the Wi-Fi request");
                        m_setup_running = false;
                        m_service.finish_with_failure();
                    }
                },
                [&](const FindWifiOutcome& find) {
                    // Without the outcome the attempt can never be reported, so the
                    // daemon stops and systemd restarts it.
                    const auto completion = make_wifi_callback(find.activation);
                    const auto on_lookup_failed = [this] { finish_no_outcome(); };
                    if (!m_wifi->find_outcome_async(find.activation, completion,
                                                    on_lookup_failed)) {
                        finish_no_outcome();
                    }
                },
                [&](const FinishWithSuccess&) {
                    m_setup_running = false;
                    m_service.finish_with_success();
                },
                [&](const FinishWithFailure&) {
                    m_setup_running = false;
                    m_service.finish_with_failure();
                },
            },
            action);
    }
}

void Controller::finish_no_outcome() {
    log::message(LOG_ERR, "Cannot find the Wi-Fi outcome");
    m_setup_running = false;
    m_service.finish_with_failure();
}

wifi::Activation::Completion Controller::make_wifi_callback(const wifi::ActivationId& activation) {
    return [this, activation](std::optional<hop::provisioning::ResultCode> failure) {
        handle_wifi_finished(activation, failure);
    };
}

} // namespace hop::daemon::provisioning
