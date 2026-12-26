#include "device_table.hpp"
#include <algorithm>
#include <cstddef>
#include <utility>
#include <variant>

namespace hop::configurator {
namespace {

using hop::security::PreSharedKey;

/** Return true if one of the entries names the device. */
bool lists(const std::vector<InventoryEntry>& entries, const std::string& device_id) {
    return std::ranges::any_of(
        entries, [&](const InventoryEntry& entry) { return entry.device_id == device_id; });
}

/** Return what the button of a row does once its issues and progress are known. */
RowAction action_of(const DeviceRow& row) {
    if (!row.nearby || !row.issues.is_ready()) {
        return RowAction::None;
    }

    switch (row.state) {
        case AttemptState::NotStarted:
            return RowAction::Start;
        case AttemptState::Queued:
        case AttemptState::Running:
            return RowAction::None;
        case AttemptState::Finished:
            break;
    }

    // A configured device needs nothing more. A check that found the device free or busy leaves
    // nothing to retry. Any other end may go better another time.
    if (!row.outcome.has_value()) {
        return RowAction::Retry;
    }

    if (std::holds_alternative<Succeeded>(*row.outcome)) {
        return RowAction::None;
    }

    const bool checked = std::holds_alternative<Free>(*row.outcome) ||
                         std::holds_alternative<InProgress>(*row.outcome);
    return checked ? RowAction::Start : RowAction::Retry;
}

/** Return whether the device of a row can be asked what it is doing now. */
bool checkable(const DeviceRow& row) {
    if (!row.nearby || !row.issues.is_ready() || row.state == AttemptState::Queued ||
        row.state == AttemptState::Running) {
        return false;
    }

    // A device that was told about its success has closed setup and answers nobody.
    const auto* succeeded =
        row.outcome.has_value() ? std::get_if<Succeeded>(&*row.outcome) : nullptr;
    return succeeded == nullptr || !succeeded->acknowledged;
}

} // namespace

void DeviceTable::load_inventory(std::vector<InventoryEntry> entries) {
    m_inventory = std::move(entries);
}

void DeviceTable::set_nearby(const std::vector<std::string>& device_ids) {
    m_nearby = std::set<std::string>(device_ids.begin(), device_ids.end());

    // A device heard again keeps its place, and a new one joins at the end.
    for (const std::string& id : device_ids) {
        if (std::ranges::find(m_found, id) == m_found.end()) {
            m_found.push_back(id);
        }
    }
}

std::size_t DeviceTable::add_row() {
    m_added.emplace_back();
    return m_inventory.size() + m_added.size() - 1;
}

bool DeviceTable::type_device_id(std::size_t row, std::string_view text) {
    InventoryEntry* entry = added_row(row);
    if (entry == nullptr) {
        return false;
    }

    entry->device_id = parse_device_id(text);
    return entry->device_id.has_value();
}

bool DeviceTable::type_key(std::size_t row, std::string_view key_hex) {
    std::optional<PreSharedKey> key = parse_key(key_hex);
    if (!key.has_value()) {
        return false;
    }

    if (InventoryEntry* entry = added_row(row)) {
        entry->psk = std::move(key);
        return true;
    }

    const std::vector<KeyedRow> rows = build();
    if (row >= rows.size() || !rows[row].row.device_id.has_value()) {
        return false;
    }

    m_typed.insert_or_assign(*rows[row].row.device_id, std::move(*key));
    return true;
}

bool DeviceTable::remove_row(std::size_t row) {
    const std::vector<KeyedRow> rows = build();
    if (row >= rows.size()) {
        return false;
    }

    const DeviceRow& removed = rows[row].row;
    if (!removed.removable) {
        return false;
    }

    if (row < m_inventory.size()) {
        m_inventory.erase(m_inventory.begin() + static_cast<std::ptrdiff_t>(row));
    } else if (row - m_inventory.size() < m_added.size()) {
        m_added.erase(m_added.begin() + static_cast<std::ptrdiff_t>(row - m_inventory.size()));
    }

    if (removed.device_id.has_value()) {
        const std::string& id = *removed.device_id;
        m_typed.erase(id);
        m_progress.erase(id);

        // The scanner reports only changes, so a device in range must stay found by hand.
        std::erase(m_found, id);
        if (m_nearby.contains(id)) {
            m_found.push_back(id);
        }
    }

    return true;
}

std::vector<DeviceRow> DeviceTable::rows() const {
    std::vector<DeviceRow> rows;
    for (KeyedRow& keyed : build()) {
        rows.push_back(std::move(keyed.row));
    }

    return rows;
}

std::optional<hop::security::TlsCredentials> DeviceTable::credentials(
    const std::string& device_id) const {
    for (const KeyedRow& keyed : build()) {
        if (keyed.row.device_id == device_id &&
            (keyed.row.action != RowAction::None || keyed.row.checkable)) {
            return hop::security::TlsCredentials{device_id, *keyed.psk};
        }
    }

    return std::nullopt;
}

void DeviceTable::attempt_queued(const std::string& device_id, std::size_t attempt) {
    m_progress.insert_or_assign(device_id, Progress{.attempt = attempt});
}

void DeviceTable::check_queued(const std::string& device_id, std::size_t check) {
    m_progress.insert_or_assign(device_id, Progress{.attempt = check, .check = true});
}

void DeviceTable::attempt_stage(std::size_t attempt, AttemptStage stage) {
    if (Progress* progress = find_attempt(attempt)) {
        progress->state = AttemptState::Running;
        progress->stage = stage;
    }
}

void DeviceTable::attempt_finished(std::size_t attempt, const AttemptOutcome& outcome) {
    if (Progress* progress = find_attempt(attempt)) {
        progress->state   = AttemptState::Finished;
        progress->outcome = outcome;
    }
}

std::vector<DeviceTable::KeyedRow> DeviceTable::build() const {
    std::vector<KeyedRow> rows;

    // A key typed for a device wins over the inventory's, because the user chose it later.
    for (const InventoryEntry& entry : m_inventory) {
        KeyedRow keyed;
        keyed.row.device_id = entry.device_id;
        keyed.psk           = entry.psk;
        keyed.row.key       = entry.psk.has_value() ? KeySource::File : KeySource::None;

        const auto typed =
            entry.device_id.has_value() ? m_typed.find(*entry.device_id) : m_typed.end();
        if (typed != m_typed.end()) {
            keyed.psk     = typed->second;
            keyed.row.key = KeySource::Typed;
        }

        rows.push_back(std::move(keyed));
    }

    // A row added by hand stays, even for a device that the inventory lists too, so the user
    // sees the duplicate instead of losing what was typed.
    for (const InventoryEntry& entry : m_added) {
        KeyedRow keyed;
        keyed.row.device_id     = entry.device_id;
        keyed.row.added_by_hand = true;
        keyed.psk               = entry.psk;
        keyed.row.key           = entry.psk.has_value() ? KeySource::Typed : KeySource::None;
        rows.push_back(std::move(keyed));
    }

    for (const std::string& id : m_found) {
        if (lists(m_inventory, id) || lists(m_added, id)) {
            continue;
        }

        KeyedRow keyed;
        keyed.row.device_id  = id;
        keyed.row.only_found = true;
        if (const auto typed = m_typed.find(id); typed != m_typed.end()) {
            keyed.psk     = typed->second;
            keyed.row.key = KeySource::Typed;
        }

        rows.push_back(std::move(keyed));
    }

    // Duplicates and repeated keys count across the file and the typed keys alike.
    std::vector<InventoryEntry> entries;
    for (const KeyedRow& keyed : rows) {
        entries.push_back({keyed.row.device_id, keyed.psk});
    }

    const std::vector<EntryIssues> issues = check_entries(entries);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        DeviceRow& row = rows[i].row;
        row.issues     = issues[i];

        if (row.device_id.has_value()) {
            row.nearby = m_nearby.contains(*row.device_id);

            if (const auto progress = m_progress.find(*row.device_id);
                progress != m_progress.end()) {
                row.state    = progress->second.state;
                row.stage    = progress->second.stage;
                row.outcome  = progress->second.outcome;
                row.checking = progress->second.check;
            }
        }

        row.action    = action_of(row);
        row.checkable = checkable(row);
        // A found device in range without a key or an outcome would come straight back as it is.
        const bool running =
            row.state == AttemptState::Queued || row.state == AttemptState::Running;
        const bool empty =
            row.only_found && row.nearby && row.key == KeySource::None && !row.outcome;
        row.removable = !running && !empty;
    }

    return rows;
}

InventoryEntry* DeviceTable::added_row(std::size_t row) {
    if (row < m_inventory.size() || row - m_inventory.size() >= m_added.size()) {
        return nullptr;
    }

    return &m_added[row - m_inventory.size()];
}

DeviceTable::Progress* DeviceTable::find_attempt(std::size_t attempt) {
    for (auto& [id, progress] : m_progress) {
        if (progress.attempt == attempt) {
            return &progress;
        }
    }

    return nullptr;
}

} // namespace hop::configurator
