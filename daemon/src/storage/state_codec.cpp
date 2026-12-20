#include "storage/state_codec.hpp"
#include "hop/detail/overloaded.hpp"
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <span>
#include <uuid/uuid.h>

namespace hop::daemon::storage::state_codec {
namespace {

inline constexpr std::string_view FORMAT_VERSION = "HOP1";
inline constexpr std::string_view PHASE_IDLE = "idle";
inline constexpr std::string_view PHASE_FAILED = "failed";
inline constexpr std::string_view PHASE_STARTING = "starting";
inline constexpr std::string_view PHASE_CLEANUP = "cleanup";
inline constexpr std::string_view PHASE_CONFIGURED = "configured";
inline constexpr std::string_view PHASE_COMPLETED = "completed";

/** Text length of a UUID without its terminating null. */
inline constexpr std::size_t UUID_TEXT_LENGTH = UUID_STR_LEN - 1;

/** The version, the phase and at most three values. */
inline constexpr std::size_t MAX_FIELDS = 5;

/** Append space-separated fields to a fixed buffer and remember any overflow. */
class RecordWriter {
  public:
    explicit RecordWriter(RecordBuffer& buffer) noexcept
        : m_begin(buffer.data()), m_next(buffer.data()), m_end(buffer.data() + buffer.size()) {}

    /** Append a text field. */
    void add(std::string_view text) noexcept {
        const std::size_t separator = m_next == m_begin ? 0 : 1;
        if (!m_valid || static_cast<std::size_t>(m_end - m_next) < separator + text.size()) {
            m_valid = false;
            return;
        }

        if (separator != 0) {
            *m_next++ = ' ';
        }

        m_next = std::copy(text.begin(), text.end(), m_next);
    }

    /** Append a decimal field. */
    void add(std::uint64_t value) noexcept {
        std::array<char, 20> digits;
        const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), value);
        add(std::string_view(digits.data(), result.ptr - digits.data()));
    }

    /** Append a lowercase UUID. A null UUID identifies no profile and invalidates the record. */
    void add(const wifi::ConnectionUuid& uuid) noexcept {
        if (uuid_is_null(uuid.data())) {
            m_valid = false;
            return;
        }

        std::array<char, UUID_STR_LEN> text;
        uuid_unparse_lower(uuid.data(), text.data());
        add(std::string_view(text.data(), UUID_TEXT_LENGTH));
    }

    /** Terminate the record and return its length. */
    [[nodiscard]]
    std::optional<std::size_t> finish() noexcept {
        if (!m_valid || m_next == m_end) {
            return std::nullopt;
        }

        *m_next++ = '\n';
        return static_cast<std::size_t>(m_next - m_begin);
    }

  private:
    char* m_begin;
    char* m_next;
    char* m_end;
    bool m_valid = true;
};

/** Fields of one record. */
struct Fields {
    std::array<std::string_view, MAX_FIELDS> values;
    std::size_t count = 0;
};

/** Split on single spaces. Reject empty fields and records with too many fields. */
std::optional<Fields> split(std::string_view line) noexcept {
    Fields fields;

    for (;;) {
        const auto end = line.find(' ');
        const auto field = line.substr(0, end);
        if (field.empty() || fields.count == MAX_FIELDS) {
            return std::nullopt;
        }

        fields.values[fields.count++] = field;

        if (end == std::string_view::npos) {
            return fields;
        }

        line.remove_prefix(end + 1);
    }
}

/** Parse a canonical unsigned decimal: no sign, no leading zeros, no overflow. */
std::optional<std::uint64_t> parse_number(std::string_view text) noexcept {
    if (text.empty() || (text.size() > 1 && text.front() == '0')) {
        return std::nullopt;
    }

    std::uint64_t value = 0;
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end) {
        return std::nullopt;
    }

    return value;
}

/** Parse a non-null UUID written exactly as the encoder writes it. */
std::optional<wifi::ConnectionUuid> parse_uuid(std::string_view text) noexcept {
    wifi::ConnectionUuid uuid{};

    if (text.size() != UUID_TEXT_LENGTH ||
        uuid_parse_range(text.data(), text.data() + text.size(), uuid.data()) != 0 ||
        uuid_is_null(uuid.data())) {
        return std::nullopt;
    }

    // Reject uppercase so every state has exactly one representation.
    std::array<char, UUID_STR_LEN> canonical;
    uuid_unparse_lower(uuid.data(), canonical.data());
    if (text != std::string_view(canonical.data(), UUID_TEXT_LENGTH)) {
        return std::nullopt;
    }

    return uuid;
}

} // namespace

// std::visit throws only for a valueless variant. These states are trivially copyable and
// can never become valueless.
// NOLINTNEXTLINE(bugprone-exception-escape)
std::optional<std::size_t> encode(RecordBuffer& buffer, const provisioning::State& state) noexcept {
    RecordWriter record(buffer);
    record.add(FORMAT_VERSION);

    // Write the phase and the fields needed to restore this state.
    std::visit(detail::Overloaded{
                   [&](const provisioning::IdleState&) { record.add(PHASE_IDLE); },
                   [&](const provisioning::FailedState& failed) {
                       record.add(PHASE_FAILED);
                       record.add(failed.id);
                       record.add(static_cast<std::uint64_t>(failed.code));
                   },
                   [&](const provisioning::StartingState& starting) {
                       record.add(PHASE_STARTING);
                       record.add(starting.activation.attempt_id);
                       record.add(starting.activation.profile_uuid);
                   },
                   [&](const provisioning::CleanupState& cleanup) {
                       record.add(PHASE_CLEANUP);
                       record.add(cleanup.activation.attempt_id);
                       record.add(cleanup.activation.profile_uuid);
                       record.add(static_cast<std::uint64_t>(cleanup.code));
                   },
                   [&](const provisioning::ConfiguredState& configured) {
                       record.add(PHASE_CONFIGURED);
                       record.add(configured.id);
                   },
                   [&](const provisioning::CompletedState& completed) {
                       record.add(PHASE_COMPLETED);
                       record.add(completed.id);
                   },
               },
               state);
    return record.finish();
}

std::optional<provisioning::State> decode(std::string_view record) noexcept {
    if (!record.ends_with('\n')) {
        return std::nullopt;
    }

    record.remove_suffix(1);

    const auto fields = split(record);
    if (!fields || fields->count < 2 || fields->values[0] != FORMAT_VERSION) {
        return std::nullopt;
    }

    const auto phase = fields->values[1];
    const auto values = std::span(fields->values).subspan(2, fields->count - 2);

    if (phase == PHASE_IDLE && values.empty()) {
        return provisioning::IdleState{};
    }

    if (values.empty()) {
        return std::nullopt;
    }

    const auto id = parse_number(values[0]);
    if (!id) {
        return std::nullopt;
    }

    if (phase == PHASE_CONFIGURED && values.size() == 1) {
        return provisioning::ConfiguredState{*id};
    }

    if (phase == PHASE_COMPLETED && values.size() == 1) {
        return provisioning::CompletedState{*id};
    }

    if (phase == PHASE_FAILED && values.size() == 2) {
        const auto code = parse_number(values[1]);
        if (!code) {
            return std::nullopt;
        }

        return provisioning::FailedState{*id, hop::provisioning::ResultCode{*code}};
    }

    if ((phase == PHASE_STARTING && values.size() == 2) ||
        (phase == PHASE_CLEANUP && values.size() == 3)) {
        const auto uuid = parse_uuid(values[1]);
        if (!uuid) {
            return std::nullopt;
        }

        if (phase == PHASE_CLEANUP) {
            const auto code = parse_number(values[2]);
            if (!code) {
                return std::nullopt;
            }

            return provisioning::CleanupState{{*id, *uuid}, hop::provisioning::ResultCode{*code}};
        }

        return provisioning::StartingState{{*id, *uuid}};
    }

    return std::nullopt;
}

} // namespace hop::daemon::storage::state_codec
