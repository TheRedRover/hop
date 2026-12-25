#ifndef HOP_CONFIGURATOR_SRC_GUI_ROW_DELEGATES_HPP
#define HOP_CONFIGURATOR_SRC_GUI_ROW_DELEGATES_HPP

#include <QStyledItemDelegate>

namespace hop::configurator::gui {

/** Edits a key in a masked field, so the key never shows on screen. */
class KeyDelegate final : public QStyledItemDelegate {
    Q_OBJECT

  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option,
                          const QModelIndex& index) const override;
};

/**
 * Draws a button in each cell of a column, with the text and icon the model gives, and reports
 * a click. The model's ENABLED_ROLE says whether the button works now.
 */
class ButtonDelegate final : public QStyledItemDelegate {
    Q_OBJECT

  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                     const QModelIndex& index) override;

  signals:
    /** The button of a row was clicked while it worked. */
    void clicked(int row);
};

} // namespace hop::configurator::gui

#endif // HOP_CONFIGURATOR_SRC_GUI_ROW_DELEGATES_HPP
