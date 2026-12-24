#ifndef HOP_LIB_INCLUDE_HOP_CONFIGURATOR_INVENTORY_HPP
#define HOP_LIB_INCLUDE_HOP_CONFIGURATOR_INVENTORY_HPP

#include "hop/security/pre_shared_key.hpp"
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace hop::configurator {

/**
 * One device that may be configured: a row of the inventory.
 *
 * Invalid text is not kept: an invalid ID may be a key in the wrong column, and the inventory
 * must never show a key.
 */
struct InventoryEntry {
    std::optional<std::string> device_id;           ///< Absent if missing or invalid.
    std::optional<hop::security::PreSharedKey> psk; ///< Absent if missing or invalid.
};

/** What keeps an entry out of a batch. */
struct EntryIssues {
    bool invalid_id   = false; ///< Missing, or not eight hex digits.
    bool invalid_key  = false; ///< Missing, or not 64 hex digits.
    bool duplicate_id = false; ///< Another entry names the same device.
    bool repeated_key = false; ///< Another entry has the same key.

    /** Return true if nothing keeps the entry out of a batch. */
    [[nodiscard]]
    bool is_ready() const noexcept {
        return !invalid_id && !invalid_key && !duplicate_id && !repeated_key;
    }
};

/**
 * Read a device ID as typed. Surrounding spaces do not count, and either letter case works.
 *
 * @return The ID in upper case, as the device advertises it, or std::nullopt if it is invalid.
 */
[[nodiscard]]
std::optional<std::string> parse_device_id(std::string_view text);

/** Read a key as typed, in hex. Surrounding spaces do not count. */
[[nodiscard]]
std::optional<hop::security::PreSharedKey> parse_key(std::string_view text);

/** Build an entry from the text of both fields, however the client got them. */
[[nodiscard]]
InventoryEntry make_entry(std::string_view device_id, std::string_view key_hex);

/** Check each entry by itself and against the others. Return the issues in entry order. */
[[nodiscard]]
std::vector<EntryIssues> check_entries(std::span<const InventoryEntry> entries);

} // namespace hop::configurator

#endif // HOP_LIB_INCLUDE_HOP_CONFIGURATOR_INVENTORY_HPP
