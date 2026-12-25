#include "gui/device_table_model.hpp"
#include <QApplication>
#include <QBrush>
#include <QPalette>
#include <QStringList>
#include <QStyle>
#include <utility>

namespace hop::configurator::gui {
namespace {

/** Explain what keeps a row from starting, or return an empty text if nothing does. */
QString describe(const DeviceRow& row) {
    QStringList problems;
    if (row.issues.invalid_id) {
        problems << QStringLiteral("The ID must be eight hex digits.");
    }

    if (row.issues.invalid_key) {
        problems << QStringLiteral("The key must be 64 hex digits.");
    }

    if (row.issues.duplicate_id) {
        problems << QStringLiteral("Another row has the same ID.");
    }

    if (row.issues.repeated_key) {
        problems << QStringLiteral("Another row has the same key.");
    }

    if (problems.isEmpty() && !row.nearby) {
        problems << QStringLiteral("Waiting for the scanner to find the device.");
    }

    return problems.join(QLatin1Char('\n'));
}

/** Return the text of the ID cell, or a hint when the row has no valid ID. */
QString id_text(const DeviceRow& row) {
    if (row.device_id.has_value()) {
        return QString::fromStdString(*row.device_id);
    }

    return row.added_by_hand ? QStringLiteral("Type the ID") : QStringLiteral("Invalid ID");
}

/** Return the text of the key cell. It names the key's source and never shows the key. */
QString key_text(const DeviceRow& row) {
    switch (row.key) {
        case KeySource::File:
            return QStringLiteral("From file");
        case KeySource::Typed:
            return QStringLiteral("Typed");
        case KeySource::None:
            break;
    }

    return QStringLiteral("Type the key");
}

} // namespace

void DeviceTableModel::add_found(const std::string& device_id) {
    m_table.add_found(device_id);
    refresh();
}

void DeviceTableModel::load_inventory(std::vector<InventoryEntry> entries) {
    beginResetModel();
    m_table.load_inventory(std::move(entries));
    m_rows = m_table.rows();
    endResetModel();
}

QModelIndex DeviceTableModel::add_row() {
    const auto row = static_cast<int>(m_table.add_row());
    beginInsertRows({}, row, row);
    m_rows = m_table.rows();
    endInsertRows();
    return index(row, IdColumn);
}

void DeviceTableModel::remove_row(int row) {
    if (row < 0 || !m_table.remove_row(static_cast<std::size_t>(row))) {
        return;
    }

    // A found device may come back at the end, so the rows after it shift.
    beginResetModel();
    m_rows = m_table.rows();
    endResetModel();
}

int DeviceTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

int DeviceTableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant DeviceTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= rowCount()) {
        return {};
    }

    const DeviceRow& row = m_rows[static_cast<std::size_t>(index.row())];
    const int column     = index.column();

    if (role == Qt::DisplayRole) {
        switch (column) {
            case IdColumn:
                return id_text(row);
            case NearbyColumn:
                return row.nearby ? QStringLiteral("Yes") : QStringLiteral("No");
            case KeyColumn:
                return key_text(row);
            default:
                return {};
        }
    }

    // Editors start empty: an ID is retyped whole, and a key is never shown.
    if (role == Qt::EditRole) {
        return QString();
    }

    // Hints read as placeholders, so they do not look like data.
    if (role == Qt::ForegroundRole) {
        const bool hint = (column == IdColumn && !row.device_id.has_value()) ||
                          (column == KeyColumn && row.key == KeySource::None);
        if (hint) {
            return QApplication::palette().brush(QPalette::PlaceholderText);
        }

        return {};
    }

    if (role == Qt::ToolTipRole && (column == IdColumn || column == KeyColumn)) {
        const QString problems = describe(row);
        return problems.isEmpty() ? QVariant() : QVariant(problems);
    }

    if (role == Qt::DecorationRole && column == RemoveColumn) {
        return QApplication::style()->standardIcon(QStyle::SP_TrashIcon);
    }

    if (role == ENABLED_ROLE && column == RemoveColumn) {
        return row.removable;
    }

    return {};
}

QVariant DeviceTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }

    switch (section) {
        case IdColumn:
            return QStringLiteral("Device ID");
        case NearbyColumn:
            return QStringLiteral("Nearby");
        case KeyColumn:
            return QStringLiteral("Key");
        default:
            return {};
    }
}

Qt::ItemFlags DeviceTableModel::flags(const QModelIndex& index) const {
    Qt::ItemFlags flags = QAbstractTableModel::flags(index);
    if (!index.isValid() || index.row() >= rowCount()) {
        return flags;
    }

    // A running attempt keeps the row as it is.
    const DeviceRow& row = m_rows[static_cast<std::size_t>(index.row())];
    if (row.state == AttemptState::Queued || row.state == AttemptState::Running) {
        return flags;
    }

    const bool editable =
        (index.column() == IdColumn && row.added_by_hand) ||
        (index.column() == KeyColumn && (row.device_id.has_value() || row.added_by_hand));
    return editable ? flags | Qt::ItemIsEditable : flags;
}

bool DeviceTableModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    if (role != Qt::EditRole || !index.isValid()) {
        return false;
    }

    const auto row  = static_cast<std::size_t>(index.row());
    QByteArray text = value.toString().toUtf8();
    if (text.isEmpty()) {
        return false;
    }

    bool accepted = false;
    if (index.column() == IdColumn) {
        accepted = m_table.type_device_id(row, text.toStdString());
        if (!accepted) {
            emit refused(QStringLiteral("A device ID is eight hex digits, such as 3F9A12C4."));
        }
    } else if (index.column() == KeyColumn) {
        accepted = m_table.type_key(row, std::string_view(text.constData(), text.size()));
        if (!accepted) {
            emit refused(QStringLiteral("A key is 64 hex digits."));
        }
    }

    // The typed key stays only in the table, which parsed it already.
    text.fill('\0');
    refresh();
    return accepted;
}

void DeviceTableModel::refresh() {
    std::vector<DeviceRow> rows = m_table.rows();
    const auto old_count        = static_cast<int>(m_rows.size());
    const auto new_count        = static_cast<int>(rows.size());

    if (new_count < old_count) {
        beginResetModel();
        m_rows = std::move(rows);
        endResetModel();
        return;
    }

    // Found devices join at the end, so an editor open in another row stays where it is.
    if (new_count > old_count) {
        beginInsertRows({}, old_count, new_count - 1);
        m_rows = std::move(rows);
        endInsertRows();
    } else {
        m_rows = std::move(rows);
    }

    if (old_count > 0) {
        emit dataChanged(index(0, 0), index(old_count - 1, ColumnCount - 1));
    }
}

} // namespace hop::configurator::gui
