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

/** Describe a reply by type, attempt ID and code. */
std::string describe(const hop::provisioning::Reply& message) {
    namespace p = hop::provisioning;

    // Include the stage or outcome only for replies that carry one.
    return std::visit(
        detail::Overloaded{
            [](const p::Accepted& m) { return with_id("Accepted", m.attempt_id); },
            [](const p::Progress& m) {
                return with_id("Progress", m.attempt_id) + ' ' + std::string(to_string(m.stage));
            },
            [](const p::Result& m) {
                const std::string_view outcome =
                    m.error_code ? to_string(*m.error_code) : std::string_view("success");
                return with_id("Result", m.attempt_id) + ' ' + std::string(outcome);
            },
            [](const p::Error& m) {
                return with_id("Error", m.attempt_id) + ' ' + std::string(to_string(m.code));
            },
        },
        message);
}

} // namespace

std::string describe(const State& state) {
    // Select the log fields for the current state without exposing the profile UUID.
    return std::visit(
        detail::Overloaded{
            [](const IdleState&) { return std::string("Idle"); },
            [](const FailedState& s) {
                return with_id("Failed", s.id) + ' ' + std::string(to_string(s.code));
            },
            [](const StartingState& s) { return with_id("Starting", s.activation.attempt_id); },
            [](const CleanupState& s) {
                return with_id("Cleanup", s.activation.attempt_id) + ' ' +
                       std::string(to_string(s.code));
            },
            [](const ConfiguredState& s) { return with_id("Configured", s.id); },
            [](const CompletedState& s) { return with_id("Completed", s.id); },
        },
        state);
}

std::string describe(const Action& action) {
    // Describe the action using its reply or attempt ID when available.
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
