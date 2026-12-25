#ifndef HOP_CONFIGURATOR_SRC_GUI_DEVICE_TABLE_MODEL_HPP
#define HOP_CONFIGURATOR_SRC_GUI_DEVICE_TABLE_MODEL_HPP

#include "device_table.hpp"
#include <QAbstractTableModel>
#include <QString>
#include <string>
#include <vector>

namespace hop::configurator::gui {

/** Shows a DeviceTable in a table view and passes the user's edits back to it. */
class DeviceTableModel final : public QAbstractTableModel {
    Q_OBJECT

  public:
    /** The columns, in display order. */
    enum Column {
        IdColumn,     ///< The device ID, typed into rows added by hand.
        NearbyColumn, ///< Whether the scanner has found the device.
        KeyColumn,    ///< Where the key comes from. The key itself is never shown.
        RemoveColumn, ///< The button that removes the row.
        ColumnCount,  ///< Not a column: how many there are.
    };

    /** Tells a button delegate whether its button works now. */
    static constexpr int ENABLED_ROLE = Qt::UserRole;

    /** Start with an empty table. */
    explicit DeviceTableModel(QObject* parent = nullptr) : QAbstractTableModel(parent) {}

    /** Show a device the scanner has found. */
    void add_found(const std::string& device_id);

    /** Replace the inventory. */
    void load_inventory(std::vector<InventoryEntry> entries);

    /** Add an empty row and return its index, so the view can start editing it. */
    QModelIndex add_row();

    /** Remove a row if the table allows it. */
    void remove_row(int row);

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
};

} // namespace hop::configurator::gui

#endif // HOP_CONFIGURATOR_SRC_GUI_DEVICE_TABLE_MODEL_HPP
