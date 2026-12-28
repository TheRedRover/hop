#include "gui/device_table_model.hpp"
#include "gui/icons.hpp"
#include "gui/theme.hpp"
#include "hop/detail/overloaded.hpp"
#include "hop/provisioning/codes.hpp"
#include <QApplication>
#include <QBrush>
#include <QPalette>
#include <QStringList>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <utility>
#include <variant>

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

/** Return what a running attempt is doing now. */
QString stage_text(const std::optional<AttemptStage>& stage) {
    if (!stage.has_value()) {
        return QStringLiteral("Starting");
    }

    switch (*stage) {
        case AttemptStage::Connecting:
            return QStringLiteral("Connecting");
        case AttemptStage::Configuring:
            return QStringLiteral("Provisioning");
        case AttemptStage::Reconnecting:
            return QStringLiteral("Reconnecting");
    }

    return QStringLiteral("Running");
}

/** Return why the device could not join the network. */
QString result_text(provisioning::ResultCode code) {
    switch (code) {
        case provisioning::ResultCode::Interrupted:
            return QStringLiteral("Join interrupted");
        case provisioning::ResultCode::AuthenticationFailed:
            return QStringLiteral("Wi-Fi authentication failed");
        case provisioning::ResultCode::NetworkNotFound:
            return QStringLiteral("Network not found");
        case provisioning::ResultCode::NoAddress:
            return QStringLiteral("No IP address");
        case provisioning::ResultCode::Timeout:
            return QStringLiteral("Join timed out");
        case provisioning::ResultCode::ConnectionFailed:
            break;
    }

    return QStringLiteral("Could not join");
}

/** Return why the device refused the request. */
QString error_text(provisioning::ErrorCode code) {
    switch (code) {
        case provisioning::ErrorCode::InvalidCredentials:
            return QStringLiteral("Wi-Fi settings refused");
        case provisioning::ErrorCode::AttemptActive:
            return QStringLiteral("Busy with another attempt");
        case provisioning::ErrorCode::AttemptAlreadyCompleted:
            return QStringLiteral("Attempt already used");
        case provisioning::ErrorCode::ConfigurationClosed:
            return QStringLiteral("Setup already closed");
    }

    return QStringLiteral("Refused");
}

/** Return why the attempt could not reach the device. */
QString unreachable_text(int error) {
    switch (error) {
        case -EPROTO:
            return QStringLiteral("Wrong key");
        case -ECANCELED:
            return QStringLiteral("Cancelled");
        case -EHOSTDOWN:
            return QStringLiteral("Out of range");
        case -ETIMEDOUT:
            return QStringLiteral("No answer");
        default:
            return QStringLiteral("Unreachable: %1").arg(QString::fromLocal8Bit(strerror(-error)));
    }
}

/** Return how an attempt ended. */
QString outcome_text(const AttemptOutcome& outcome) {
    // By outcome: each one names its own reason.
    return std::visit(
        hop::detail::Overloaded{
            [](const Succeeded& succeeded) {
                return succeeded.acknowledged ? QStringLiteral("Configured")
                                              : QStringLiteral("Configured, setup still open");
            },
            [](const Failed& failed) { return result_text(failed.code); },
            [](const Rejected& rejected) { return error_text(rejected.code); },
            [](const Unreachable& unreachable) { return unreachable_text(unreachable.error); },
            [](const Free&) { return QStringLiteral("Not configured"); },
            [](const InProgress&) { return QStringLiteral("Provisioning"); },
        },
        outcome);
}

/** Return the status text of a row. */
QString status_text(const DeviceRow& row) {
    switch (row.state) {
        case AttemptState::NotStarted:
            return row.action == RowAction::Start ? QStringLiteral("Ready") : QString();
        case AttemptState::Queued:
            return QStringLiteral("Waiting");
        case AttemptState::Running:
            return row.checking ? QStringLiteral("Checking") : stage_text(row.stage);
        case AttemptState::Finished:
            break;
    }

    return row.outcome.has_value() ? outcome_text(*row.outcome) : QString();
}

/** Return how a row's status is coloured. */
DeviceTableModel::Tone status_tone(const DeviceRow& row) {
    using Tone = DeviceTableModel::Tone;
    switch (row.state) {
        case AttemptState::NotStarted:
            return Tone::Neutral;
        case AttemptState::Queued:
            return Tone::Waiting;
        case AttemptState::Running:
            return Tone::Busy;
        case AttemptState::Finished:
            break;
    }

    if (!row.outcome.has_value()) {
        return Tone::Neutral;
    }

    if (std::holds_alternative<Succeeded>(*row.outcome)) {
        return Tone::Success;
    }

    // A free device is as good as a new one, and a busy one is waited for.
    if (std::holds_alternative<Free>(*row.outcome)) {
        return Tone::Neutral;
    }

    if (std::holds_alternative<InProgress>(*row.outcome)) {
        return Tone::Waiting;
    }

    // A cancelled attempt did nothing wrong.
    const auto* unreachable = std::get_if<Unreachable>(&*row.outcome);
    if (unreachable != nullptr && unreachable->error == -ECANCELED) {
        return Tone::Waiting;
    }

    return Tone::Danger;
}

// The texts of the action button.
const QString START_TEXT = QStringLiteral("Start");
const QString RETRY_TEXT = QStringLiteral("Retry");

/** Return the text of the action button, which is disabled for a row that cannot start yet. */
QString action_text(const DeviceRow& row) {
    switch (row.action) {
        case RowAction::Start:
            return START_TEXT;
        case RowAction::Retry:
            return RETRY_TEXT;
        case RowAction::None:
            break;
    }

    return row.state == AttemptState::NotStarted ? START_TEXT : QString();
}

} // namespace

QStringList DeviceTableModel::action_texts() {
    return {START_TEXT, RETRY_TEXT};
}

void DeviceTableModel::set_nearby(const std::vector<std::string>& device_ids) {
    m_table.set_nearby(device_ids);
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

    beginRemoveRows({}, row, row);
    m_rows.erase(m_rows.begin() + row);
    endRemoveRows();

    // A found device whose listed row went joins the end as a found device.
    refresh();
}

std::optional<hop::security::TlsCredentials> DeviceTableModel::credentials(int row) const {
    if (row < 0 || row >= rowCount()) {
        return std::nullopt;
    }

    const std::optional<std::string>& device_id = m_rows[static_cast<std::size_t>(row)].device_id;
    if (!device_id.has_value()) {
        return std::nullopt;
    }

    return m_table.credentials(*device_id);
}

void DeviceTableModel::attempt_queued(const std::string& device_id, std::size_t attempt) {
    m_table.attempt_queued(device_id, attempt);
    refresh();
}

void DeviceTableModel::check_queued(const std::string& device_id, std::size_t check) {
    m_table.check_queued(device_id, check);
    refresh();
}

void DeviceTableModel::attempt_stage(std::size_t attempt, AttemptStage stage) {
    m_table.attempt_stage(attempt, stage);
    refresh();
}

void DeviceTableModel::attempt_finished(std::size_t attempt, const AttemptOutcome& outcome) {
    m_table.attempt_finished(attempt, outcome);
    refresh();
}

DeviceTableModel::Overview DeviceTableModel::overview() const {
    Overview overview;
    overview.rows = static_cast<int>(m_rows.size());
    for (const DeviceRow& row : m_rows) {
        overview.found += row.nearby ? 1 : 0;
        overview.ready += row.action == RowAction::Start ? 1 : 0;

        // A cancelled attempt is grey like a queued one, but it no longer runs.
        const Tone tone = status_tone(row);
        overview.configured += tone == Tone::Success ? 1 : 0;
        overview.failed += tone == Tone::Danger ? 1 : 0;
        overview.running +=
            row.state == AttemptState::Queued || row.state == AttemptState::Running ? 1 : 0;
    }

    return overview;
}

bool DeviceTableModel::can_start(int row) const {
    return row >= 0 && row < rowCount() &&
           m_rows[static_cast<std::size_t>(row)].action != RowAction::None;
}

bool DeviceTableModel::can_check(int row) const {
    return row >= 0 && row < rowCount() && m_rows[static_cast<std::size_t>(row)].checkable;
}

bool DeviceTableModel::any_action() const {
    return std::ranges::any_of(m_rows,
                               [](const DeviceRow& row) { return row.action != RowAction::None; });
}

bool DeviceTableModel::any_check() const {
    return std::ranges::any_of(m_rows, [](const DeviceRow& row) { return row.checkable; });
}

void DeviceTableModel::advance_animation() {
    ++m_frame;

    // Only the spinners change, and no editor is ever open in a status cell.
    for (std::size_t row = 0; row < m_rows.size(); ++row) {
        if (status_tone(m_rows[row]) == Tone::Busy) {
            const QModelIndex cell = index(static_cast<int>(row), StatusColumn);
            emit dataChanged(cell, cell, {FRAME_ROLE});
        }
    }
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
            case KeyColumn:
                return key_text(row);
            case StatusColumn:
                return status_text(row);
            case ActionColumn:
                return action_text(row);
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

    if (role == NEARBY_ROLE && column == IdColumn) {
        return status_tone(row) == Tone::Success ? QVariant() : QVariant(row.nearby);
    }

    if (role == TONE_ROLE && column == StatusColumn) {
        return static_cast<int>(status_tone(row));
    }

    if (role == FRAME_ROLE) {
        return m_frame;
    }

    // A key in front of the key's source, and a play or retry arrow in the action button.
    if (role == Qt::DecorationRole && column == KeyColumn && row.key != KeySource::None) {
        return line_icon(QStringLiteral("key"), theme::ICON);
    }

    if (role == Qt::DecorationRole && column == ActionColumn) {
        const QString text = action_text(row);
        if (text.isEmpty()) {
            return {};
        }

        return line_icon(text == RETRY_TEXT ? QStringLiteral("retry") : QStringLiteral("play"),
                         theme::LINK, theme::DISABLED_TEXT);
    }

    // The tooltip of the action button says why it is disabled.
    if (role == Qt::ToolTipRole && (column == IdColumn || column == KeyColumn ||
                                    (column == ActionColumn && row.action == RowAction::None))) {
        const QString problems = describe(row);
        return problems.isEmpty() ? QVariant() : QVariant(problems);
    }

    // A long status is cut short in its cell, so the tooltip shows all of it.
    if (role == Qt::ToolTipRole && column == StatusColumn) {
        const QString status = status_text(row);
        return status.isEmpty() ? QVariant() : QVariant(status);
    }

    if (role == ENABLED_ROLE && column == ActionColumn) {
        return row.action != RowAction::None;
    }

    if (role == ENABLED_ROLE && column == CheckColumn) {
        return row.checkable;
    }

    if (role == Qt::ToolTipRole && column == CheckColumn) {
        return QStringLiteral("Ask the device what it is doing");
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
            return QStringLiteral("DEVICE ID");
        case KeyColumn:
            return QStringLiteral("KEY");
        case StatusColumn:
            return QStringLiteral("STATUS");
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

    // The listed rows come first and only change in place. The found devices that nobody lists
    // follow them, and only they come and go here. Each change is reported row by row, so the
    // view keeps an editor open in any other row.
    const auto listed = [](const std::vector<DeviceRow>& list) {
        return std::ranges::count_if(list, [](const DeviceRow& row) { return !row.only_found; });
    };

    const auto listed_rows = listed(rows);
    if (listed_rows != listed(m_rows)) {
        beginResetModel();
        m_rows = std::move(rows);
        endResetModel();
        return;
    }

    // From the bottom up, so the rows above keep their indexes.
    for (auto row = static_cast<int>(m_rows.size()) - 1; row >= 0; --row) {
        const DeviceRow& old = m_rows[static_cast<std::size_t>(row)];
        const bool stays     = std::ranges::any_of(rows, [&](const DeviceRow& current) {
            return current.only_found && current.device_id == old.device_id;
        });

        if (old.only_found && !stays) {
            beginRemoveRows({}, row, row);
            m_rows.erase(m_rows.begin() + row);
            endRemoveRows();
        }
    }

    // The found devices that stayed keep their order, and new ones join at the end.
    const std::size_t kept = m_rows.size();
    for (auto row = static_cast<std::size_t>(listed_rows); row < kept; ++row) {
        if (row >= rows.size() || rows[row].device_id != m_rows[row].device_id) {
            beginResetModel();
            m_rows = std::move(rows);
            endResetModel();
            return;
        }
    }

    if (rows.size() > kept) {
        beginInsertRows({}, static_cast<int>(kept), static_cast<int>(rows.size()) - 1);
        m_rows = std::move(rows);
        endInsertRows();
    } else {
        m_rows = std::move(rows);
    }

    if (kept > 0) {
        emit dataChanged(index(0, 0), index(static_cast<int>(kept) - 1, ColumnCount - 1));
    }
}

} // namespace hop::configurator::gui
