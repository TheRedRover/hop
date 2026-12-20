#include "provisioning/describe.hpp"
#include "hop/detail/overloaded.hpp"
#include <string_view>

namespace hop::daemon::provisioning {
namespace {

/** Join a name and an attempt ID, such as "Accepted 42". */
std::string with_id(std::string_view name, hop::provisioning::AttemptId id) {
    std::string text(name);
    text += ' ';
    text += std::to_string(id);
    return text;
}

/** Describe a message by type, attempt ID and code. Configure shows no credentials. */
std::string describe(const hop::provisioning::Message& message) {
    namespace p = hop::provisioning;

    // Describe the message by its type.
    return std::visit(
        detail::Overloaded{
            [](const p::Configure& m) { return with_id("Configure", m.attempt_id); },
            [](const p::Accepted& m) { return with_id("Accepted", m.attempt_id); },
            [](const p::Progress& m) {
                return with_id("Progress", m.attempt_id) + ' ' + std::string(to_string(m.stage));
            },
            [](const p::Result& m) {
                const std::string_view outcome =
                    m.error_code ? to_string(*m.error_code) : std::string_view("success");
                return with_id("Result", m.attempt_id) + ' ' + std::string(outcome);
            },
            [](const p::GetResult& m) { return with_id("GetResult", m.attempt_id); },
            [](const p::Acknowledge& m) { return with_id("Acknowledge", m.attempt_id); },
            [](const p::Error& m) {
                return with_id("Error", m.attempt_id) + ' ' + std::string(to_string(m.code));
            },
        },
        message);
}

} // namespace

std::string describe(const State& state) {
    // Describe the state by its type.
    return std::visit(
        detail::Overloaded{
            [](const IdleState&) { return std::string("Idle"); },
            [](const FailedState& s) {
                return with_id("Failed", s.id) + ' ' + std::string(to_string(s.code));
            },
            [](const StartingState& s) { return with_id("Starting", s.activation.attempt_id); },
            [](const ConfiguredState& s) { return with_id("Configured", s.id); },
            [](const CompletedState& s) { return with_id("Completed", s.id); },
        },
        state);
}

std::string describe(const Action& action) {
    // Describe the action by its type.
    return std::visit(
        detail::Overloaded{
            [](const SendToConfigurator& a) { return "send " + describe(a.message); },
            [](const StartWifi& a) { return with_id("start Wi-Fi", a.activation.attempt_id); },
            [](const FindWifiOutcome& a) {
                return with_id("find Wi-Fi outcome", a.activation.attempt_id);
            },
            [](const FinishWithSuccess&) { return std::string("finish with success"); },
            [](const FinishWithFailure&) { return std::string("finish with failure"); },
        },
        action);
}

} // namespace hop::daemon::provisioning
