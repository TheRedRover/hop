#include "hop/log/log.hpp"
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <systemd/sd-journal.h>
#include <utility>

namespace hop::log {
namespace {

/** A typo in HOP_LOG_LEVEL must not silence errors, so unknown names mean info. */
inline constexpr int DEFAULT_LEVEL = LOG_INFO;

/** The least severe priority that is still logged. */
int level() noexcept {
    static const int value = [] {
        const char* name = std::getenv("HOP_LOG_LEVEL");
        return name ? parse_level(name).value_or(DEFAULT_LEVEL) : DEFAULT_LEVEL;
    }();
    return value;
}

} // namespace

void message(int priority, std::string_view message, std::string_view detail) {
    // A larger syslog priority is less severe.
    if (priority > level()) {
        return;
    }

    const int message_length = static_cast<int>(message.size());
    const int detail_length = static_cast<int>(detail.size());

    // systemd sets INVOCATION_ID for every service it starts.
    if (std::getenv("INVOCATION_ID") &&
        sd_journal_print(priority, "%.*s%.*s", message_length, message.data(), detail_length,
                         detail.data()) >= 0) {
        return;
    }

    std::fprintf(stderr, "%s: %.*s%.*s\n", program_invocation_short_name, message_length,
                 message.data(), detail_length, detail.data());
}

void failure(std::string_view operation, int error) {
    message(LOG_ERR, operation, std::strerror(-error));
}

std::optional<int> parse_level(std::string_view name) noexcept {
    static constexpr std::array<std::pair<std::string_view, int>, 5> LEVELS{{
        {"debug", LOG_DEBUG},
        {"info", LOG_INFO},
        {"notice", LOG_NOTICE},
        {"warning", LOG_WARNING},
        {"err", LOG_ERR},
    }};

    for (const auto& [known, priority] : LEVELS) {
        if (name == known) {
            return priority;
        }
    }

    return std::nullopt;
}

} // namespace hop::log
