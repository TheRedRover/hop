#include "hop/provisioning/reply_text.hpp"
#include "hop/detail/overloaded.hpp"
#include <string_view>
#include <variant>

namespace hop::provisioning {

namespace {

/** Join the reply name, its attempt ID and any detail, such as "result 42: Timeout". */
std::string line(std::string_view name, AttemptId id, std::string_view detail = {}) {
    std::string text(name);
    text += ' ';
    text += std::to_string(id);

    if (!detail.empty()) {
        text += ": ";
        text += detail;
    }

    return text;
}

} // namespace

std::string to_string(const Reply& reply) {
    // Add the stage or the outcome for the replies that carry one. Idle has no attempt ID.
    return std::visit(
        detail::Overloaded{
            [](const Accepted& accepted) { return line("accepted", accepted.attempt_id); },
            [](const Progress& progress) {
                return line("progress", progress.attempt_id, to_string(progress.stage));
            },
            [](const Result& result) {
                if (result.error_code.has_value()) {
                    return line("result", result.attempt_id, to_string(*result.error_code));
                }

                return line("result", result.attempt_id, "success");
            },
            [](const Error& error) {
                return line("error", error.attempt_id, to_string(error.code));
            },
            [](const Idle&) { return std::string("idle"); },
        },
        reply);
}

} // namespace hop::provisioning
