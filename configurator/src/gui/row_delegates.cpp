#include "gui/row_delegates.hpp"
#include "gui/device_table_model.hpp"
#include <QApplication>
#include <QIcon>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QStyleOptionButton>

namespace hop::configurator::gui {
namespace {

/** Describe the button of a cell as the style draws it. */
QStyleOptionButton button_option(const QStyleOptionViewItem& option, const QModelIndex& index) {
    QStyleOptionButton button;
    button.rect     = option.rect.adjusted(2, 2, -2, -2);
    button.text     = index.data(Qt::DisplayRole).toString();
    button.icon     = index.data(Qt::DecorationRole).value<QIcon>();
    button.iconSize = QSize(16, 16);
    button.state    = QStyle::State_Raised;
    if (index.data(DeviceTableModel::ENABLED_ROLE).toBool()) {
        button.state |= QStyle::State_Enabled;
    }

    return button;
}

} // namespace

QWidget* KeyDelegate::createEditor(QWidget* parent, const QStyleOptionViewItem& /*option*/,
                                   const QModelIndex& /*index*/) const {
    auto* editor = new QLineEdit(parent);
    editor->setEchoMode(QLineEdit::Password);
    editor->setPlaceholderText(QStringLiteral("64 hex digits"));
    return editor;
}

void ButtonDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                           const QModelIndex& index) const {
    const QStyleOptionButton button = button_option(option, index);
    if (button.text.isEmpty() && button.icon.isNull()) {
        return;
    }

    QApplication::style()->drawControl(QStyle::CE_PushButton, &button, painter);
}

QSize ButtonDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const QStyleOptionButton button = button_option(option, index);
    const QSize content(option.fontMetrics.horizontalAdvance(button.text) + 28, 24);
    return QApplication::style()->sizeFromContents(QStyle::CT_PushButton, &button, content);
}

bool ButtonDelegate::editorEvent(QEvent* event, QAbstractItemModel* /*model*/,
                                 const QStyleOptionViewItem& option, const QModelIndex& index) {
    if (event->type() != QEvent::MouseButtonRelease) {
        return false;
    }

    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() != Qt::LeftButton || !option.rect.contains(mouse->position().toPoint()) ||
        !index.data(DeviceTableModel::ENABLED_ROLE).toBool()) {
        return false;
    }

    emit clicked(index.row());
    return true;
}

} // namespace hop::configurator::gui
