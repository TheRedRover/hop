#include "provisioning_state_machine.hpp"

namespace hop::daemon {

ProvisioningStateMachine::Outcome
ProvisioningStateMachine::accept_attempt(const Configure& request) {
    if (m_state.active_attempt) {
        return Rejection::AttemptActive;
    }

    if (!request.is_valid()) {
        return Rejection::InvalidCredentials;
    }

    const auto attempt_id = request.attempt_id;
    if (m_state.latest_result) {
        if (!m_state.latest_result->error_code) {
            return Rejection::ConfigurationClosed;
        }

        if (m_state.latest_result->attempt_id == attempt_id) {
            return Rejection::AttemptAlreadyCompleted;
        }
    }

    m_state.active_attempt = ActiveAttempt{attempt_id, AttemptPhase::Accepted};
    return provisioning::Accepted{attempt_id};
}

bool ProvisioningStateMachine::start_attempt(provisioning::AttemptId attempt_id) noexcept {
    auto& active = m_state.active_attempt;
    if (!active || active->id != attempt_id || active->phase != AttemptPhase::Accepted) {
        return false;
    }

    active->phase = AttemptPhase::Starting;
    return true;
}

bool ProvisioningStateMachine::finish_attempt(Result outcome) noexcept {
    const auto& active = m_state.active_attempt;
    if (!active || active->id != outcome.attempt_id || active->phase != AttemptPhase::Starting) {
        return false;
    }

    m_state.latest_result = outcome;
    m_state.active_attempt.reset();
    return true;
}

std::optional<ProvisioningStateMachine::Result>
ProvisioningStateMachine::get_result(GetResult query) const noexcept {
    if (!m_state.latest_result || m_state.latest_result->attempt_id != query.attempt_id) {
        return std::nullopt;
    }

    return m_state.latest_result;
}

} // namespace hop::daemon
