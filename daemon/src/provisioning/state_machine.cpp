#include "provisioning/state_machine.hpp"
#include "hop/detail/overloaded.hpp"
#include "hop/provisioning/error_code.hpp"
#include <utility>

namespace hop::daemon::provisioning {
namespace {

using detail::Overloaded;
using hop::provisioning::Accepted;
using hop::provisioning::AttemptId;
using hop::provisioning::Error;
using hop::provisioning::ErrorCode;
using hop::provisioning::Progress;
using hop::provisioning::ProgressStage;
using hop::provisioning::Reply;
using hop::provisioning::Result;
using hop::provisioning::ResultCode;

// -----------------------------------------------------------------------------
// State transitions
//
// The on_* handlers below only decide which rule applies. Each comment explains the
// if_save_fails choice, which depends on whether Wi-Fi has already been touched.
// -----------------------------------------------------------------------------

/**
 * Idle or Failed -> Starting: reply Accepted and start connecting to Wi-Fi.
 *
 * Save fails: Wi-Fi is untouched, so the configurator gets StorageWriteFailed and may retry.
 */
Transition start_attempt(const wifi::ActivationId& activation) {
    const auto id = activation.attempt_id;
    return {
        StartingState{activation},
        {SendToConfigurator{Accepted{id}}, StartWifi{activation}},
        {SendToConfigurator{Error{id, ErrorCode::StorageWriteFailed}}},
    };
}

/**
 * Record the connection outcome or the confirmed removal of a failed candidate.
 *
 * Save fails: storage is broken and Wi-Fi may already be connected, so an error reply could
 * be false. Restart in the last saved state to recover the outcome or retry cleanup.
 */
Transition record_outcome(AttemptId id, std::optional<ResultCode> failure) {
    State next = ConfiguredState{id};

    if (failure) {
        next = FailedState{id, *failure};
    }

    return {
        std::move(next),
        {SendToConfigurator{Result{id, failure}}},
        {FinishWithFailure{}},
    };
}

/**
 * Configured -> Completed: stop BLE setup.
 *
 * Save fails: the saved Configured is still true, so the configurator gets StorageWriteFailed
 * and may acknowledge again.
 */
Transition close_setup(AttemptId id) {
    return {
        CompletedState{id},
        {FinishWithSuccess{}},
        {SendToConfigurator{Error{id, ErrorCode::StorageWriteFailed}}},
    };
}

// -----------------------------------------------------------------------------
// Answers that keep the state
// -----------------------------------------------------------------------------

/** Do nothing. */
Transition ignore() {
    return {};
}

/** Send one message to the configurator. */
Actions send(Reply message) {
    return {SendToConfigurator{std::move(message)}};
}

/** Send an error to the configurator. */
Transition reject(AttemptId id, ErrorCode code) {
    return {std::nullopt, send(Error{id, code}), {}};
}

} // namespace

// -----------------------------------------------------------------------------
// State
// -----------------------------------------------------------------------------

StateMachine::StateMachine(State saved) noexcept : m_state(std::move(saved)) {}

const State& StateMachine::state() const noexcept {
    return m_state;
}

void StateMachine::enter(State saved) noexcept {
    m_state = std::move(saved);
}

// -----------------------------------------------------------------------------
// Event handlers: which rule applies?
// -----------------------------------------------------------------------------

Actions StateMachine::on_startup() const {
    if (const auto* starting = std::get_if<StartingState>(&m_state)) {
        return {FindWifiOutcome{starting->activation}};
    }

    if (const auto* cleanup = std::get_if<CleanupState>(&m_state)) {
        return {FindWifiOutcome{cleanup->activation, cleanup->code}};
    }

    return {};
}

Transition StateMachine::on_configure(const ConfigureRequest& request) const {
    const auto id = request.activation.attempt_id;

    // Use the current state to decide whether this request can start a new attempt.
    return std::visit(
        Overloaded{
            [&](const IdleState&) {
                if (!request.credentials_valid) {
                    return reject(id, ErrorCode::InvalidCredentials);
                }

                return start_attempt(request.activation);
            },
            [&](const FailedState& failed) {
                if (!request.credentials_valid) {
                    return reject(id, ErrorCode::InvalidCredentials);
                }

                // A retry needs a fresh ID so the failure stays identifiable.
                if (failed.id == id) {
                    return reject(id, ErrorCode::AttemptAlreadyCompleted);
                }

                return start_attempt(request.activation);
            },
            // One attempt at a time, even for a repeated request with the same ID.
            [&](const StartingState&) { return reject(id, ErrorCode::AttemptActive); },
            [&](const CleanupState&) { return reject(id, ErrorCode::AttemptActive); },
            [&](const ConfiguredState&) { return reject(id, ErrorCode::ConfigurationClosed); },
            [&](const CompletedState&) { return reject(id, ErrorCode::ConfigurationClosed); },
        },
        m_state);
}

Actions StateMachine::on_get_result(AttemptId id) const {
    const Reply unknown = Error{id, ErrorCode::UnknownAttempt};

    // Use the current state to choose the progress, result or error for this attempt ID.
    return std::visit(
        Overloaded{
            [&](const IdleState&) { return send(unknown); },
            [&](const FailedState& failed) {
                if (failed.id != id) {
                    return send(unknown);
                }

                return send(Result{id, failed.code});
            },
            [&](const StartingState& starting) {
                if (starting.activation.attempt_id != id) {
                    return send(unknown);
                }

                return send(Progress{id, ProgressStage::Connecting});
            },
            [&](const CleanupState& cleanup) {
                if (cleanup.activation.attempt_id != id) {
                    return send(unknown);
                }

                return send(Progress{id, ProgressStage::CleaningUp});
            },
            [&](const ConfiguredState& configured) {
                if (configured.id != id) {
                    return send(unknown);
                }

                return send(Result{id, std::nullopt});
            },
            [&](const CompletedState&) { return send(Error{id, ErrorCode::ConfigurationClosed}); },
        },
        m_state);
}

Transition StateMachine::on_acknowledge(AttemptId id) const {
    // Only the acknowledgement of a saved success matters. Early or stray ones are ignored.
    const auto* configured = std::get_if<ConfiguredState>(&m_state);
    if (!configured || configured->id != id) {
        return ignore();
    }

    return close_setup(id);
}

Transition StateMachine::on_wifi_finished(const wifi::ActivationId& activation,
                                          std::optional<ResultCode> failure) const {
    if (const auto* cleanup = std::get_if<CleanupState>(&m_state)) {
        // Only confirmation of the original failure can finish cleanup.
        if (cleanup->activation != activation || failure != cleanup->code) {
            return ignore();
        }

        return record_outcome(activation.attempt_id, cleanup->code);
    }

    const auto* starting = std::get_if<StartingState>(&m_state);
    if (!starting || starting->activation != activation) {
        return ignore();
    }

    return record_outcome(activation.attempt_id, failure);
}

Transition StateMachine::on_cleanup_started(const wifi::ActivationId& activation,
                                            ResultCode code) const {
    const auto* starting = std::get_if<StartingState>(&m_state);
    if (!starting || starting->activation != activation) {
        return ignore();
    }

    // A restart during Delete must retry removal even if the candidate is still active.
    return {.next_state = CleanupState{activation, code},
            .actions = {},
            .if_save_fails = {FinishWithFailure{}}};
}

Transition StateMachine::on_wifi_unresolved(const wifi::ActivationId& activation) const {
    const auto* starting = std::get_if<StartingState>(&m_state);
    const auto* cleanup = std::get_if<CleanupState>(&m_state);

    if ((starting && starting->activation == activation) ||
        (cleanup && cleanup->activation == activation)) {
        // Leave the durable UUID intact so the next start can reconcile with NetworkManager.
        return {.next_state = std::nullopt, .actions = {FinishWithFailure{}}, .if_save_fails = {}};
    }

    return ignore();
}

} // namespace hop::daemon::provisioning
