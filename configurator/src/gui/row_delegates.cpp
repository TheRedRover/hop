#include "gui/row_delegates.hpp"
#include "gui/device_table_model.hpp"
#include "gui/icons.hpp"
#include "gui/theme.hpp"
#include <QApplication>
#include <QColor>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>

namespace hop::configurator::gui {
namespace {

using Tone = DeviceTableModel::Tone;

// Room between a cell's edge and what a delegate draws in it, as the style sheet's padding.
constexpr int CELL_PADDING = 12;

// The size of the icons in front of text.
constexpr int ICON_SIZE = 15;

// The size of the dot that shows whether a device is near.
constexpr int DOT_SIZE = 7;

// Room between an icon or dot and what follows it.
constexpr int GAP = 8;

// How far the spinner turns each frame, in degrees.
constexpr int SPINNER_STEP = 30;

// How much of a circle the spinner draws, in degrees.
constexpr int SPINNER_SPAN = 270;

// The height of a button in a row, and the width of the trash can's.
constexpr int BUTTON_HEIGHT = 28;

// The corner radius of the trash can's red background.
constexpr qreal CORNER_RADIUS = 5;

/** Draw the cell's background, so selected rows stay highlighted under a custom drawing. */
void paint_background(QPainter* painter, const QStyleOptionViewItem& option) {
    QStyleOptionViewItem background = option;
    background.text.clear();
    background.icon       = QIcon();
    const QWidget* widget = option.widget;
    QStyle* style         = widget != nullptr ? widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &background, painter, widget);
}

/** Return a square of the given size, centred on a point's height at a left edge. */
QRect square_at(int left, int centre_y, int size) {
    return {left, centre_y - size / 2, size, size};
}

/** Draw text from a left edge to the cell's right edge, cut off with an ellipsis if needed. */
void paint_text(QPainter* painter, const QStyleOptionViewItem& option, int left,
                const QString& text, const QColor& colour) {
    const QRect area(left, option.rect.top(), option.rect.right() - left - CELL_PADDING,
                     option.rect.height());
    painter->setPen(colour);
    painter->drawText(area, Qt::AlignVCenter | Qt::AlignLeft,
                      option.fontMetrics.elidedText(text, Qt::ElideRight, area.width()));
}

/** Return the colour of a status, and the icon in front of it, or an empty name for none. */
std::pair<QRgb, QString> status_look(Tone tone) {
    switch (tone) {
        case Tone::Waiting:
            return {theme::WAITING, QStringLiteral("clock")};
        case Tone::Busy:
            return {theme::BUSY, QString()};
        case Tone::Success:
            return {theme::SUCCESS, QStringLiteral("check")};
        case Tone::Danger:
            return {theme::DANGER, QStringLiteral("error")};
        case Tone::Neutral:
            break;
    }

    return {theme::SOFT_TEXT, QString()};
}

} // namespace

QWidget* KeyDelegate::createEditor(QWidget* parent, const QStyleOptionViewItem& /*option*/,
                                   const QModelIndex& /*index*/) const {
    auto* editor = new QLineEdit(parent);
    editor->setEchoMode(QLineEdit::Password);
    editor->setPlaceholderText(QStringLiteral("64 hex digits"));
    return editor;
}

void DeviceIdDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                             const QModelIndex& index) const {
    // A row without an ID shows the model's hint in the placeholder colour, as any cell would.
    if (index.data(Qt::ForegroundRole).isValid()) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }

    const QVariant nearby = index.data(DeviceTableModel::NEARBY_ROLE);

    paint_background(painter, option);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    const int centre = option.rect.center().y() + 1;
    int left         = option.rect.left() + CELL_PADDING;
    painter->drawPixmap(square_at(left, centre, ICON_SIZE),
                        icon_pixmap(QStringLiteral("cpu"), theme::ICON, ICON_SIZE));
    left += ICON_SIZE + GAP;

    // A configured device has no dot, but its ID stays in line with the others.
    if (nearby.isValid()) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(nearby.toBool() ? theme::FOUND : theme::NOT_FOUND));
        painter->drawEllipse(square_at(left, centre, DOT_SIZE));
    }

    left += DOT_SIZE + GAP;

    QStyleOptionViewItem text_option = option;
    text_option.font.setWeight(QFont::Medium);
    painter->setFont(text_option.font);
    paint_text(painter, text_option, left, index.data().toString(), QColor(theme::TEXT));
    painter->restore();
}

void StatusDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                           const QModelIndex& index) const {
    paint_background(painter, option);

    const QString text = index.data(Qt::DisplayRole).toString();
    if (text.isEmpty()) {
        return;
    }

    const auto tone           = static_cast<Tone>(index.data(DeviceTableModel::TONE_ROLE).toInt());
    const auto [colour, icon] = status_look(tone);
    const int centre          = option.rect.center().y() + 1;
    int left                  = option.rect.left() + CELL_PADDING;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    if (tone == Tone::Busy) {
        // Qt counts angles in sixteenths of a degree, counterclockwise.
        const int frame = index.data(DeviceTableModel::FRAME_ROLE).toInt();
        painter->setPen(QPen(QColor(colour), 1.7, Qt::SolidLine, Qt::RoundCap));
        painter->setBrush(Qt::NoBrush);
        painter->drawArc(square_at(left, centre, ICON_SIZE - 3).translated(1, 0),
                         -frame * SPINNER_STEP * 16, SPINNER_SPAN * 16);
        left += ICON_SIZE + GAP;
    } else if (!icon.isEmpty()) {
        painter->drawPixmap(square_at(left, centre, ICON_SIZE),
                            icon_pixmap(icon, colour, ICON_SIZE));
        left += ICON_SIZE + GAP;
    }

    paint_text(painter, option, left, text, QColor(colour));
    painter->restore();
}

QRect ButtonDelegate::button_rect(const QStyleOptionViewItem& option,
                                  const QModelIndex& index) const {
    const QPoint centre = option.rect.center();
    if (m_look != Look::Link) {
        return {centre.x() - BUTTON_HEIGHT / 2, centre.y() - BUTTON_HEIGHT / 2 + 1, BUTTON_HEIGHT,
                BUTTON_HEIGHT};
    }

    if (index.data(Qt::DisplayRole).toString().isEmpty()) {
        return {};
    }

    // Left-aligned, so Start and Retry line up in every row.
    return {option.rect.left() + 4, centre.y() - BUTTON_HEIGHT / 2 + 1, option.rect.width() - 8,
            BUTTON_HEIGHT};
}

void ButtonDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                           const QModelIndex& index) const {
    paint_background(painter, option);

    const QRect button = button_rect(option, index);
    if (button.isEmpty()) {
        return;
    }

    const bool enabled = index.data(DeviceTableModel::ENABLED_ROLE).toBool();
    const bool hovered = enabled && (option.state & QStyle::State_MouseOver) != 0;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    if (m_look != Look::Link) {
        const bool trash = m_look == Look::Trash;
        if (hovered) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(trash ? theme::DANGER_TINT : theme::HOVER));
            painter->drawRoundedRect(button, CORNER_RADIUS, CORNER_RADIUS);
        }

        const QRgb hover_colour = trash ? theme::DANGER_HOVER : theme::LINK;
        const QRgb colour       = !enabled  ? theme::DISABLED_TEXT
                                  : hovered ? hover_colour
                                            : theme::WAITING;
        painter->drawPixmap(
            square_at(button.center().x() - ICON_SIZE / 2 + 1, button.center().y() + 1, ICON_SIZE),
            icon_pixmap(trash ? QStringLiteral("trash") : QStringLiteral("activity"), colour,
                        ICON_SIZE));
        painter->restore();
        return;
    }

    const auto icon = index.data(Qt::DecorationRole).value<QIcon>();
    const int left  = button.left() + 4;
    icon.paint(painter, square_at(left, button.center().y() + 1, 13), Qt::AlignCenter,
               enabled ? QIcon::Normal : QIcon::Disabled);

    QFont font = option.font;
    font.setUnderline(hovered);
    painter->setFont(font);
    painter->setPen(QColor(enabled ? theme::LINK : theme::DISABLED_TEXT));
    painter->drawText(button.adjusted(4 + 13 + 7, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft,
                      index.data(Qt::DisplayRole).toString());
    painter->restore();
}

QSize ButtonDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    return {column_width(option.font, {index.data().toString()}), BUTTON_HEIGHT + 16};
}

int ButtonDelegate::column_width(const QFont& font, const QStringList& texts) const {
    if (m_look != Look::Link) {
        return BUTTON_HEIGHT + 2 * GAP;
    }

    const QFontMetrics metrics(font);
    int widest = 0;
    for (const QString& text : texts) {
        widest = qMax(widest, metrics.horizontalAdvance(text));
    }

    // The arrow, the gaps around it and the room on both sides.
    return widest + 4 + 13 + 7 + 4 + 8 + GAP;
}

bool ButtonDelegate::editorEvent(QEvent* event, QAbstractItemModel* /*model*/,
                                 const QStyleOptionViewItem& option, const QModelIndex& index) {
    if (event->type() != QEvent::MouseButtonRelease) {
        return false;
    }

    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() != Qt::LeftButton ||
        !button_rect(option, index).contains(mouse->position().toPoint()) ||
        !index.data(DeviceTableModel::ENABLED_ROLE).toBool()) {
        return false;
    }

    emit clicked(index.row());
    return true;
}

} // namespace hop::configurator::gui
