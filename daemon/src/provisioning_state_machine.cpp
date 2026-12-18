#include "provisioning_state_machine.hpp"

namespace hop::daemon {

ProvisioningStateMachine::Outcome
ProvisioningStateMachine::handle_configure(const Configure& request) {
    if (m_active_attempt) {
        return Rejection::AttemptActive;
    }

    if (!request.is_valid()) {
        return Rejection::InvalidCredentials;
    }

    const auto attempt_id = request.attempt_id;
    if (m_latest_result) {
        if (!m_latest_result->error_code) {
            return Rejection::ConfigurationClosed;
        }

        if (m_latest_result->attempt_id == attempt_id) {
            return Rejection::AttemptAlreadyCompleted;
        }
    }

    m_active_attempt = attempt_id;
    return Accepted{attempt_id};
}

bool ProvisioningStateMachine::finish_attempt(Result outcome) noexcept {
    if (!m_active_attempt || *m_active_attempt != outcome.attempt_id) {
        return false;
    }

    m_latest_result = outcome;
    m_active_attempt.reset();
    return true;
}

std::optional<ProvisioningStateMachine::Result>
ProvisioningStateMachine::get_result(GetResult query) const noexcept {
    if (!m_latest_result || m_latest_result->attempt_id != query.attempt_id) {
        return std::nullopt;
    }

    return m_latest_result;
}

} // namespace hop::daemon
