#include "hop/configurator/inventory.hpp"
#include "hop/device/device_id.hpp"
#include <algorithm>
#include <cstddef>

namespace hop::configurator {
namespace {

using hop::security::PreSharedKey;

inline constexpr std::string_view SPACES = " \t";

/** Return the text without surrounding spaces. */
std::string_view trim(std::string_view text) {
    const std::size_t begin = text.find_first_not_of(SPACES);
    if (begin == std::string_view::npos) {
        return {};
    }

    return text.substr(begin, text.find_last_not_of(SPACES) - begin + 1);
}

/** Return true if both entries have a key and the keys are equal. */
bool same_key(const InventoryEntry& first, const InventoryEntry& second) {
    return first.psk.has_value() && second.psk.has_value() &&
           std::ranges::equal(first.psk->bytes(), second.psk->bytes());
}

} // namespace

std::optional<std::string> parse_device_id(std::string_view text) {
    std::string id(trim(text));
    std::ranges::transform(id, id.begin(), [](char c) {
        return c >= 'a' && c <= 'f' ? static_cast<char>(c - 'a' + 'A') : c;
    });

    if (!hop::device::is_valid_id(id)) {
        return std::nullopt;
    }

    return id;
}

std::optional<PreSharedKey> parse_key(std::string_view text) {
    return PreSharedKey::parse(trim(text));
}

InventoryEntry make_entry(std::string_view device_id, std::string_view key_hex) {
    return {parse_device_id(device_id), parse_key(key_hex)};
}

std::vector<EntryIssues> check_entries(std::span<const InventoryEntry> entries) {
    std::vector<EntryIssues> issues(entries.size());

    for (std::size_t i = 0; i < entries.size(); ++i) {
        issues[i].invalid_id  = !entries[i].device_id.has_value();
        issues[i].invalid_key = !entries[i].psk.has_value();

        // Compare with every later entry and mark both, so that each side shows the conflict.
        for (std::size_t j = i + 1; j < entries.size(); ++j) {
            if (entries[i].device_id.has_value() && entries[i].device_id == entries[j].device_id) {
                issues[i].duplicate_id = true;
                issues[j].duplicate_id = true;
            }

            if (same_key(entries[i], entries[j])) {
                issues[i].repeated_key = true;
                issues[j].repeated_key = true;
            }
        }
    }

    return issues;
}

} // namespace hop::configurator
