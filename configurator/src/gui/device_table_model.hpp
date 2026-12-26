#ifndef HOP_CONFIGURATOR_SRC_GUI_DEVICE_TABLE_MODEL_HPP
#define HOP_CONFIGURATOR_SRC_GUI_DEVICE_TABLE_MODEL_HPP

#include "device_table.hpp"
#include <QAbstractTableModel>
#include <QString>
#include <QStringList>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace hop::configurator::gui {

/** Shows a DeviceTable in a table view and passes the user's edits back to it. */
class DeviceTableModel final : public QAbstractTableModel {
    Q_OBJECT

  public:
    /** The columns, in display order. */
    enum Column {
        IdColumn,     ///< The device ID, typed into rows added by hand, and whether it is near.
        KeyColumn,    ///< Where the key comes from. The key itself is never shown.
        StatusColumn, ///< How far the attempt has got, or how it ended.
        ActionColumn, ///< The button that starts or retries the attempt.
        CheckColumn,  ///< The button that asks the device what it is doing.
        RemoveColumn, ///< The button that removes the row.
        ColumnCount,  ///< Not a column: how many there are.
    };

    /** How a status cell is coloured, and which mark stands in front of its text. */
    enum class Tone {
        Neutral, ///< Nothing has happened yet: soft text, no mark.
        Waiting, ///< Queued, cancelled, or busy with another attempt: grey text with a clock.
        Busy,    ///< Running: blue text with a spinner.
        Success, ///< Configured: green text with a check mark.
        Danger,  ///< Failed: red text with an exclamation mark.
    };

    /** Tells a button delegate whether its button works now. */
    static constexpr int ENABLED_ROLE = Qt::UserRole;

    /** Gives a status cell its Tone, as an int. */
    static constexpr int TONE_ROLE = Qt::UserRole + 1;

    /** Gives the frame of the spinner in busy cells, as an int that keeps growing. */
    static constexpr int FRAME_ROLE = Qt::UserRole + 2;

    /**
     * Tells the ID cell whether the scanner hears the device now, or nothing once the device is
     * configured, because it stops advertising then.
     */
    static constexpr int NEARBY_ROLE = Qt::UserRole + 3;

    /** The counts that the overview shows. */
    struct Overview {
        int rows       = 0; ///< Every row.
        int found      = 0; ///< Rows whose device the scanner has found.
        int ready      = 0; ///< Rows whose Start button works.
        int configured = 0; ///< Rows whose device joined the network.
        int failed     = 0; ///< Rows whose last attempt failed.
        int running    = 0; ///< Rows whose attempt or check is queued or running.
    };

    /** Return every text the action button can show, so a view can make room for the widest. */
    [[nodiscard]]
    static QStringList action_texts();

    /** Start with an empty table. */
    explicit DeviceTableModel(QObject* parent = nullptr) : QAbstractTableModel(parent) {}

    /** Show which devices the scanner hears now. */
    void set_nearby(const std::vector<std::string>& device_ids);

    /** Replace the inventory. */
    void load_inventory(std::vector<InventoryEntry> entries);

    /** Add an empty row and return its index, so the view can start editing it. */
    QModelIndex add_row();

    /** Remove a row if the table allows it. */
    void remove_row(int row);

    /**
     * Return what an attempt or a status check needs to reach the device of a row whose start or
     * check button works, or nullopt for any other row.
     */
    [[nodiscard]]
    std::optional<hop::security::TlsCredentials> credentials(int row) const;

    /** Record that the device's attempt was pushed to the queue under this number. */
    void attempt_queued(const std::string& device_id, std::size_t attempt);

    /** Record that a status check of the device was pushed to the queue under this number. */
    void check_queued(const std::string& device_id, std::size_t check);

    /** Show a stage of a queued attempt. */
    void attempt_stage(std::size_t attempt, AttemptStage stage);

    /** Show how a queued attempt ended. */
    void attempt_finished(std::size_t attempt, const AttemptOutcome& outcome);

    /** Count the rows for the overview. */
    [[nodiscard]]
    Overview overview() const;

    /** Return whether the action button of a row works now. */
    [[nodiscard]]
    bool can_start(int row) const;

    /** Return whether the check button of a row works now. */
    [[nodiscard]]
    bool can_check(int row) const;

    /** Return whether any row's action button works now. */
    [[nodiscard]]
    bool any_action() const;

    /** Return whether any row's check button works now. */
    [[nodiscard]]
    bool any_check() const;

    /** Move every spinner one frame on. */
    void advance_animation();

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;

  signals:
    /** Something the user typed was refused, with a reason to show. */
    void refused(const QString& reason);

  private:
    /** Show the table's rows again after a change, keeping open editors where it can. */
    void refresh();

    DeviceTable m_table;
    std::vector<DeviceRow> m_rows; // What the view shows now.
    int m_frame = 0;               // The spinner frame of busy cells.
};

} // namespace hop::configurator::gui

#endif // HOP_CONFIGURATOR_SRC_GUI_DEVICE_TABLE_MODEL_HPP
