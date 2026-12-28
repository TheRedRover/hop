#ifndef HOP_CONFIGURATOR_SRC_DEVICE_TABLE_HPP
#define HOP_CONFIGURATOR_SRC_DEVICE_TABLE_HPP

#include "hop/configurator/attempt.hpp"
#include "hop/configurator/inventory.hpp"
#include "hop/security/pre_shared_key.hpp"
#include "hop/security/tls_session.hpp"
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace hop::configurator {

/** Where the key of a row comes from. */
enum class KeySource {
    None,  ///< No valid key yet.
    File,  ///< The inventory file.
    Typed, ///< Typed into the table, which wins over the file.
};

/** How far the attempt or status check of a row has got. */
enum class AttemptState {
    NotStarted, ///< Never pushed to the queue.
    Queued,     ///< Waiting for a worker.
    Running,    ///< A worker runs it, at the stage in DeviceRow::stage.
    Finished,   ///< Ended with DeviceRow::outcome.
};

/** What the button of a row does. */
enum class RowAction {
    None,  ///< No action available.
    Start, ///< Start its first attempt, or one after a check found the device free or busy.
    Retry, ///< Start a new attempt after one that did not succeed.
};

/** One row as the user interface shows it. It never holds the key itself. */
struct DeviceRow {
    std::optional<std::string> device_id; ///< Absent until a valid ID is known.
    bool added_by_hand = false;           ///< Added with add_row(), so its ID can be typed.
    bool only_found    = false;           ///< Found, and listed by neither inventory nor user.
    bool nearby        = false;           ///< The scanner has found the device.
    KeySource key      = KeySource::None; ///< Where its key comes from.
    EntryIssues issues;                   ///< What keeps it from starting, from any source.
    AttemptState state = AttemptState::NotStarted; ///< How far its attempt has got.
    std::optional<AttemptStage> stage;             ///< The latest stage while it runs.
    std::optional<AttemptOutcome> outcome;         ///< How its last attempt ended.
    RowAction action = RowAction::None;            ///< What its button does.
    bool checking    = false; ///< Its latest task is a status check, not an attempt.
    bool checkable   = false; ///< Its device can be asked what it is doing now.
    bool removable   = true;  ///< Its row has something to remove and no attempt of it runs.

    /** Which button to show, even when a check or a missing advertisement disables it. */
    [[nodiscard]]
    RowAction button_action() const;
};

/**
 * Joins the devices the scanner finds with the inventory and the rows and keys typed into the
 * table, and follows the attempt of each device. The rows are the inventory in file order, then
 * the rows added by hand, then the found devices that neither lists. Rows are named by their
 * index in that order, as a table view names them.
 *
 * It keeps no threads and no locks: call it from the user interface's thread.
 */
class DeviceTable {
  public:
    /** Replace the inventory. Added rows, typed keys, found devices and attempts stay. */
    void load_inventory(std::vector<InventoryEntry> entries);

    /**
     * Take the devices that the scanner hears now. A device that has gone stays in the table,
     * with its action disabled until the scanner hears it again.
     */
    void set_nearby(const std::vector<std::string>& device_ids);

    /** Add an empty row for the user to fill in, and return its index. */
    std::size_t add_row();

    /**
     * Take the ID typed into a row added by hand. An invalid ID leaves the row without one.
     *
     * @return False if the ID is invalid or the row was not added by hand.
     */
    bool type_device_id(std::size_t row, std::string_view text);

    /**
     * Take the key typed into a row, which wins over the inventory's.
     *
     * @return False if the key is not 64 hex digits, or the row has neither an ID nor was added
     *         by hand.
     */
    bool type_key(std::size_t row, std::string_view key_hex);

    /**
     * Remove a row, whatever its source, with its typed key and its last outcome. A device that
     * the scanner hears now comes back at once, as a found device without a key at the end. Any
     * other comes back only when the scanner hears it again.
     *
     * @return False unless the row is removable.
     */
    bool remove_row(std::size_t row);

    /** Return the rows in display order. */
    [[nodiscard]]
    std::vector<DeviceRow> rows() const;

    /**
     * Return what an attempt or a status check needs to reach a device whose row can start,
     * retry or be checked, or nullopt for any other device.
     */
    [[nodiscard]]
    std::optional<hop::security::TlsCredentials> credentials(const std::string& device_id) const;

    /** Record that the device's attempt was pushed to the queue under this number. */
    void attempt_queued(const std::string& device_id, std::size_t attempt);

    /** Record that a status check of the device was pushed to the queue under this number. It
     * replaces the last outcome once it ends, as an attempt does. */
    void check_queued(const std::string& device_id, std::size_t check);

    /** Record a stage of a queued attempt. An unknown number is ignored. */
    void attempt_stage(std::size_t attempt, AttemptStage stage);

    /** Record how a queued attempt ended. An unknown number is ignored. */
    void attempt_finished(std::size_t attempt, const AttemptOutcome& outcome);

  private:
    /** A row with its key, which never leaves the table. */
    struct KeyedRow {
        DeviceRow row;                                  ///< What the user interface sees.
        std::optional<hop::security::PreSharedKey> psk; ///< The key an attempt would use.
    };

    /** The attempt or status check of one device. */
    struct Progress {
        std::size_t attempt = 0;                    ///< The queue's number for it.
        bool check          = false;                ///< It is a status check.
        AttemptState state  = AttemptState::Queued; ///< How far it has got.
        std::optional<AttemptStage> stage;          ///< The latest stage.
        std::optional<AttemptOutcome> outcome;      ///< How it ended.
    };

    /** Build every row with its key, its issues and its button. */
    [[nodiscard]]
    std::vector<KeyedRow> build() const;

    /** Return the row added by hand at this display index, or nullptr for any other row. */
    InventoryEntry* added_row(std::size_t row);

    /** Return the progress of the attempt with this number, or nullptr. */
    Progress* find_attempt(std::size_t attempt);

    std::vector<InventoryEntry> m_inventory;
    std::vector<InventoryEntry> m_added; // Rows added by hand, with their typed IDs and keys.
    std::vector<std::string> m_found;    // In the order the scanner first heard them.
    std::set<std::string> m_nearby;      // The devices the scanner hears now.
    std::map<std::string, hop::security::PreSharedKey> m_typed; // Keys of the other rows.
    std::map<std::string, Progress> m_progress;
};

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_SRC_DEVICE_TABLE_HPP
