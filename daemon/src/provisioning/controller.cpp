#include "provisioning/controller.hpp"
#include "hop/detail/overloaded.hpp"
#include <utility>
#include <uuid/uuid.h>

namespace hop::daemon {

ConnectionUuid generate_profile_uuid() {
    ConnectionUuid uuid{};
    uuid_generate_random(uuid.data());
    return uuid;
}

ProvisioningController::ProvisioningController(std::unique_ptr<WifiActivation> wifi,
                                               ProvisioningStore& store,
                                               ProvisioningService& service, UuidGenerator new_uuid)
    : m_store(store), m_service(service), m_new_uuid(std::move(new_uuid)), m_wifi(std::move(wifi)) {
}

StartupResult ProvisioningController::start() {
    const auto saved = m_store.load();
    if (!saved) {
        return StartupResult::StorageError;
    }

    m_machine.emplace(*saved);
    if (std::holds_alternative<CompletedState>(*saved)) {
        return StartupResult::AlreadyCompleted;
    }

    m_serving = true;
    const Actions actions = m_machine->on_startup();
    std::optional<wifi::WifiCredentials> no_credentials;
    execute(actions, no_credentials);
    return StartupResult::Serve;
}

void ProvisioningController::handle_configure(provisioning::Configure request,
                                              std::weak_ptr<ProvisioningSession> session) {
    if (!begin_request(session)) {
        return;
    }
    const ConfigureRequest event{{request.attempt_id, m_new_uuid()}, request.is_valid()};
    const Transition transition = m_machine->on_configure(event);
    apply(transition, std::move(request.credentials));
}

void ProvisioningController::handle_get_result(provisioning::GetResult query,
                                               std::weak_ptr<ProvisioningSession> session) {
    if (!begin_request(session)) {
        return;
    }
    const Actions actions = m_machine->on_get_result(query.attempt_id);
    std::optional<wifi::WifiCredentials> no_credentials;
    execute(actions, no_credentials);
}

void ProvisioningController::handle_acknowledge(provisioning::Acknowledge ack,
                                                std::weak_ptr<ProvisioningSession> session) {
    if (!begin_request(session)) {
        return;
    }
    const Transition transition = m_machine->on_acknowledge(ack.attempt_id);
    apply(transition);
}

bool ProvisioningController::begin_request(const std::weak_ptr<ProvisioningSession>& session) {
    if (!m_serving || session.expired()) {
        return false;
    }
    m_session = session;
    return true;
}

void ProvisioningController::handle_wifi_finished(const ActivationId& activation,
                                                  std::optional<provisioning::ResultCode> failure) {
    if (!m_serving) {
        return;
    }
    const Transition transition = m_machine->on_wifi_finished(activation, failure);
    apply(transition);
}

void ProvisioningController::apply(const Transition& transition,
                                   std::optional<wifi::WifiCredentials> credentials) {
    if (transition.next_state) {
        if (!m_store.save(*transition.next_state)) {
            execute(transition.if_save_fails, credentials);
            return;
        }
        m_machine->enter(*transition.next_state);
    }
    execute(transition.actions, credentials);
    // Unused credentials are destroyed here, when the request ends.
}

void ProvisioningController::execute(const Actions& actions,
                                     std::optional<wifi::WifiCredentials>& credentials) {
    for (const auto& action : actions) {
        if (!m_serving) {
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
                               m_serving = false;
                               m_service.finish_with_failure();
                               return;
                           }
                           auto settings = std::move(*credentials);
                           credentials.reset();
                           m_wifi->start(start.activation, std::move(settings),
                                         completion_for(start.activation));
                       },
                       [&](const RecoverWifi& recover) {
                           m_wifi->recover(recover.activation, completion_for(recover.activation));
                       },
                       [&](const FinishWithSuccess&) {
                           m_serving = false;
                           m_service.finish_with_success();
                       },
                       [&](const FinishWithFailure&) {
                           m_serving = false;
                           m_service.finish_with_failure();
                       },
                   },
                   action);
    }
}

WifiActivation::Completion ProvisioningController::completion_for(const ActivationId& activation) {
    return [this, activation](std::optional<provisioning::ResultCode> failure) {
        handle_wifi_finished(activation, failure);
    };
}

} // namespace hop::daemon
