#include "provisioning/state_machine.hpp"
#include "hop/detail/overloaded.hpp"
#include <utility>
#include <variant>

namespace hop::daemon::provisioning {
namespace {

using detail::Overloaded;

// Messages the state machine replies with.
using hop::provisioning::Accepted;
using hop::provisioning::AttemptId;
using hop::provisioning::Error;
using hop::provisioning::Progress;
using hop::provisioning::Reply;
using hop::provisioning::Result;

// Codes inside those messages.
using hop::provisioning::ErrorCode;
using hop::provisioning::ProgressStage;
using hop::provisioning::ResultCode;

/** Reply with an error and keep the state. */
Decision reject(AttemptId id, ErrorCode code) {
    return {Error{id, code}, Effect::None};
}

} // namespace

StateMachine::StateMachine(State initial) noexcept : m_state(std::move(initial)) {}

const State& StateMachine::state() const noexcept {
    return m_state;
}

Decision StateMachine::on_configure(const ConfigureRequest& request) {
    // By state:
    // - Idle, Failed: start the attempt, or reject bad credentials or a reused ID.
    // - Starting: reply AttemptActive.
    // - Configured: reply ConfigurationClosed.
    // The handlers take the state by value, because start_attempt() replaces it.
    const Overloaded handle{
        [&](IdleState) { return start_attempt(request, std::nullopt); },
        [&](FailedState failed) { return start_attempt(request, failed.id); },
        [&](StartingState) { return reject(request.id, ErrorCode::AttemptActive); },
        [&](ConfiguredState) { return reject(request.id, ErrorCode::ConfigurationClosed); },
    };

    return std::visit(handle, m_state);
}

Decision StateMachine::start_attempt(const ConfigureRequest& request,
                                     std::optional<AttemptId> failed_id) {
    if (!request.credentials_valid) {
        return reject(request.id, ErrorCode::InvalidCredentials);
    }

    if (failed_id.has_value() && *failed_id == request.id) {
        return reject(request.id, ErrorCode::AttemptAlreadyCompleted);
    }

    m_state = StartingState{request.id};
    return {Accepted{request.id}, Effect::StartWifi};
}

Decision StateMachine::on_acknowledge(AttemptId id) const {
    // By state:
    // - Configured with the same ID: close setup, without a reply.
    // - Anything else: ignore it.
    const Overloaded handle{
        [](const IdleState&) { return Decision{}; },
        [](const FailedState&) { return Decision{}; },
        [](const StartingState&) { return Decision{}; },
        [&](const ConfiguredState& configured) {
            if (configured.id != id) {
                return Decision{};
            }

            return Decision{std::nullopt, Effect::CompleteSetup};
        },
    };

    return std::visit(handle, m_state);
}

Decision StateMachine::on_wifi_finished(AttemptId id, std::optional<ResultCode> failure) {
    // By state:
    // - Starting with the same ID: enter Failed or Configured and reply with the Result.
    // - Anything else: ignore it, for example a late outcome of an earlier attempt.
    // The handlers take the state by value, because one of them replaces it.
    const Overloaded handle{
        [](IdleState) { return Decision{}; },
        [](FailedState) { return Decision{}; },
        [&](StartingState starting) {
            if (starting.id != id) {
                return Decision{};
            }

            if (failure.has_value()) {
                m_state = FailedState{id, *failure};
            } else {
                m_state = ConfiguredState{id};
            }

            return Decision{Result{id, failure}, Effect::None};
        },
        [](ConfiguredState) { return Decision{}; },
    };

    return std::visit(handle, m_state);
}

Reply StateMachine::on_get_result(AttemptId id) const {
    // By state, for the attempt that the state holds:
    // - Idle: none, so UnknownAttempt.
    // - Failed: Result with the failure code.
    // - Starting: Progress Connecting.
    // - Configured: Result with success.
    // Any other ID gets UnknownAttempt.
    const Reply unknown = Error{id, ErrorCode::UnknownAttempt};

    const Overloaded handle{
        [&](const IdleState&) { return unknown; },
        [&](const FailedState& failed) -> Reply {
            if (failed.id != id) {
                return unknown;
            }

            return Result{id, failed.code};
        },
        [&](const StartingState& starting) -> Reply {
            if (starting.id != id) {
                return unknown;
            }

            return Progress{id, ProgressStage::Connecting};
        },
        [&](const ConfiguredState& configured) -> Reply {
            if (configured.id != id) {
                return unknown;
            }

            return Result{id, std::nullopt};
        },
    };

    return std::visit(handle, m_state);
}

} // namespace hop::daemon::provisioning
