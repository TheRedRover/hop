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

/** Build a transition that keeps the current state and requests an error reply. */
Transition reject(AttemptId id, ErrorCode code) {
    return {std::nullopt, Error{id, code}};
}

/** Return a rejection or a transition to Starting. Invalid credentials take priority. */
Transition evaluate_attempt(const ConfigureRequest& request,
                            std::optional<AttemptId> failed_id = std::nullopt) {
    const auto id = request.id;
    if (!request.credentials_valid) {
        return reject(id, ErrorCode::InvalidCredentials);
    }

    if (failed_id == id) {
        return reject(id, ErrorCode::AttemptAlreadyCompleted);
    }

    return {StartingState{id}, Accepted{id}, Effect::StartWifi};
}

} // namespace

// -----------------------------------------------------------------------------
// State
// -----------------------------------------------------------------------------

StateMachine::StateMachine(State initial) noexcept : m_state(std::move(initial)) {}

const State& StateMachine::state() const noexcept {
    return m_state;
}

void StateMachine::enter(State next) noexcept {
    m_state = std::move(next);
}

// -----------------------------------------------------------------------------
// Event handlers: which rule applies?
// -----------------------------------------------------------------------------

Transition StateMachine::on_configure(const ConfigureRequest& request) const {
    const auto id = request.id;

    // Only Idle and Failed allow a new attempt. Other states reject Configure immediately.
    return std::visit(
        Overloaded{
            [&](const IdleState&) { return evaluate_attempt(request); },
            [&](const FailedState& failed) { return evaluate_attempt(request, failed.id); },
            [&](const StartingState&) { return reject(id, ErrorCode::AttemptActive); },
            [&](const ConfiguredState&) { return reject(id, ErrorCode::ConfigurationClosed); },
            [&](const CompletedState&) { return reject(id, ErrorCode::ConfigurationClosed); },
        },
        m_state);
}

Reply StateMachine::on_get_result(AttemptId id) const {
    const Reply unknown = Error{id, ErrorCode::UnknownAttempt};

    // Only the attempt held by the current state can supply progress or a result.
    return std::visit<Reply>(
        Overloaded{
            [&](const IdleState&) { return unknown; },
            [&](const FailedState& failed) {
                return failed.id == id ? Reply{Result{id, failed.code}} : unknown;
            },
            [&](const StartingState& starting) {
                return starting.id == id ? Reply{Progress{id, ProgressStage::Connecting}} : unknown;
            },
            [&](const ConfiguredState& configured) {
                return configured.id == id ? Reply{Result{id, std::nullopt}} : unknown;
            },
            [&](const CompletedState&) { return Error{id, ErrorCode::ConfigurationClosed}; },
        },
        m_state);
}

Transition StateMachine::on_acknowledge(AttemptId id) const {
    // Only the matching acknowledgement in Configured can close setup.
    return std::visit(Overloaded{
                          [&](const ConfiguredState& configured) -> Transition {
                              if (configured.id != id) {
                                  return {};
                              }

                              return {CompletedState{id}, std::nullopt, Effect::CompleteSetup};
                          },
                          [](const auto&) { return Transition{}; },
                      },
                      m_state);
}

Transition StateMachine::on_wifi_finished(AttemptId id, std::optional<ResultCode> failure) const {
    // Only Starting can consume a Wi-Fi outcome, and the attempt ID must match.
    return std::visit(Overloaded{
                          [&](const StartingState& starting) -> Transition {
                              if (starting.id != id) {
                                  return {};
                              }

                              const Result result{id, failure};
                              if (failure) {
                                  return {FailedState{id, *failure}, result};
                              }

                              return {ConfiguredState{id}, result};
                          },
                          [](const auto&) { return Transition{}; },
                      },
                      m_state);
}

} // namespace hop::daemon::provisioning
