#include "provisioning/controller.hpp"
#include "hop/detail/overloaded.hpp"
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
        return StartupResult::StorageError;
    }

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
    if (!accept_request_from(session)) {
        return;
    }

    const ConfigureRequest event{{request.attempt_id, m_new_uuid()}, request.is_valid()};
    const Transition transition = m_machine.on_configure(event);
    apply_transition(transition, std::move(request.credentials));
}

void Controller::handle_get_result(hop::provisioning::GetResult query,
                                   std::weak_ptr<Session> session) {
    if (!accept_request_from(session)) {
        return;
    }

    const Actions actions = m_machine.on_get_result(query.attempt_id);
    std::optional<hop::wifi::WifiCredentials> no_credentials;
    run_actions(actions, no_credentials);
}

void Controller::handle_acknowledge(hop::provisioning::Acknowledge ack,
                                    std::weak_ptr<Session> session) {
    if (!accept_request_from(session)) {
        return;
    }

    const Transition transition = m_machine.on_acknowledge(ack.attempt_id);
    apply_transition(transition);
}

bool Controller::accept_request_from(const std::weak_ptr<Session>& session) {
    if (!m_setup_running || session.expired()) {
        return false;
    }

    m_session = session;
    return true;
}

void Controller::handle_wifi_finished(const wifi::ActivationId& activation,
                                      std::optional<hop::provisioning::ResultCode> failure) {
    if (!m_setup_running) {
        return;
    }

    const Transition transition = m_machine.on_wifi_finished(activation, failure);
    apply_transition(transition);
}

void Controller::apply_transition(const Transition& transition,
                                  std::optional<hop::wifi::WifiCredentials> credentials) {
    if (transition.next_state) {
        if (!m_store.save(*transition.next_state)) {
            run_actions(transition.if_save_fails, credentials);
            return;
        }

        m_machine.enter(*transition.next_state);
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

        std::visit(detail::Overloaded{
                       [&](const SendToConfigurator& send) {
                           if (const auto session = m_session.lock()) {
                               session->send(send.message);
                           }
                       },
                       [&](const StartWifi& start) {
                           // The machine requests StartWifi only for a Configure request.
                           if (!credentials) {
                               m_setup_running = false;
                               m_service.finish_with_failure();
                               return;
                           }

                           auto settings = std::move(*credentials);
                           credentials.reset();

                           // No completion will come for an unsent request. Starting is saved,
                           // so recovery after the restart reports the attempt.
                           if (!m_wifi->start(start.activation, std::move(settings),
                                              make_wifi_callback(start.activation))) {
                               m_setup_running = false;
                               m_service.finish_with_failure();
                           }
                       },
                       [&](const RecoverWifi& recover) {
                           m_wifi->recover(recover.activation,
                                           make_wifi_callback(recover.activation));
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

wifi::Activation::Completion Controller::make_wifi_callback(const wifi::ActivationId& activation) {
    return [this, activation](std::optional<hop::provisioning::ResultCode> failure) {
        handle_wifi_finished(activation, failure);
    };
}

} // namespace hop::daemon::provisioning
