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

} // namespace

std::string describe(const hop::provisioning::Reply& reply) {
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
        reply);
}

std::string describe(const State& state) {
    // Include the attempt ID and failure reason when the state has them.
    return std::visit(detail::Overloaded{
                          [](const IdleState&) { return std::string("Idle"); },
                          [](const FailedState& s) {
                              return with_id("Failed", s.id) + ' ' + std::string(to_string(s.code));
                          },
                          [](const StartingState& s) { return with_id("Starting", s.id); },
                          [](const ConfiguredState& s) { return with_id("Configured", s.id); },
                          [](const CompletedState& s) { return with_id("Completed", s.id); },
                      },
                      state);
}

} // namespace hop::daemon::provisioning
