#ifndef HOP_CONFIGURATOR_SRC_GUI_ROW_DELEGATES_HPP
#define HOP_CONFIGURATOR_SRC_GUI_ROW_DELEGATES_HPP

#include <QStringList>
#include <QStyledItemDelegate>

namespace hop::configurator::gui {

/** Edits a key in a masked field, so the key never shows on screen. */
class KeyDelegate final : public QStyledItemDelegate {
    Q_OBJECT

  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option,
                          const QModelIndex& index) const override;

    /** Leave the editor as it is: it starts empty, and a refresh must not wipe what was typed. */
    void setEditorData(QWidget* /*editor*/, const QModelIndex& /*index*/) const override {}
};

/**
 * Draws a device ID after a chip icon and a dot that is green while the scanner hears the
 * device. A row without an ID shows its hint as usual, and typing works as usual.
 */
class DeviceIdDelegate final : public QStyledItemDelegate {
    Q_OBJECT

  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;

    /** Leave the editor as it is: it starts empty, and a refresh must not wipe what was typed. */
    void setEditorData(QWidget* /*editor*/, const QModelIndex& /*index*/) const override {}
};

/**
 * Draws a status in the colour of the model's TONE_ROLE, after an icon that names the tone, or a
 * spinner while the attempt runs.
 */
class StatusDelegate final : public QStyledItemDelegate {
    Q_OBJECT

  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;
};

/**
 * Draws a button in each cell of a column and reports a click. The model's ENABLED_ROLE says
 * whether the button works now.
 */
class ButtonDelegate final : public QStyledItemDelegate {
    Q_OBJECT

  public:
    /** How the buttons look. */
    enum class Look {
        Link,  ///< The model's icon and text in the link colour, or nothing without a text.
        Check, ///< A pulse that turns blue under the pointer.
        Trash, ///< A trash can that turns red under the pointer.
    };

    /** Draw buttons of the given look. */
    explicit ButtonDelegate(Look look, QObject* parent = nullptr)
        : QStyledItemDelegate(parent), m_look(look) {}

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                     const QModelIndex& index) override;

    /**
     * Return how wide a column must be for a button with any of these texts in this font. An
     * icon without text ignores them.
     */
    [[nodiscard]]
    int column_width(const QFont& font, const QStringList& texts) const;

  signals:
    /** The button of a row was clicked while it worked. */
    void clicked(int row);

  private:
    /** Return where the button of a cell is drawn, or an empty rectangle if it has none. */
    [[nodiscard]]
    QRect button_rect(const QStyleOptionViewItem& option, const QModelIndex& index) const;

    Look m_look;
};

} // namespace hop::configurator::gui

#endif // HOP_CONFIGURATOR_SRC_GUI_ROW_DELEGATES_HPP
