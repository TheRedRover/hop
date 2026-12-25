#ifndef HOP_CONFIGURATOR_SRC_GUI_ICONS_HPP
#define HOP_CONFIGURATOR_SRC_GUI_ICONS_HPP

#include <QIcon>
#include <QPixmap>
#include <QRgb>
#include <QString>

namespace hop::configurator::gui {

/**
 * Draw a line icon from the resources in one colour, at a size in device-independent pixels.
 * The result is cached, so a delegate can call it on every paint. Without Qt's SVG plugin the
 * pixmap is null and nothing is drawn.
 */
[[nodiscard]]
QPixmap icon_pixmap(const QString& name, QRgb colour, int size);

/**
 * Return a line icon from the resources in one colour for buttons and items, and in another
 * colour when they are disabled.
 */
[[nodiscard]]
QIcon line_icon(const QString& name, QRgb colour, QRgb disabled_colour);

/** Return a line icon from the resources in one colour, enabled or not. */
[[nodiscard]]
inline QIcon line_icon(const QString& name, QRgb colour) {
    return line_icon(name, colour, colour);
}

} // namespace hop::configurator::gui

#endif // HOP_CONFIGURATOR_SRC_GUI_ICONS_HPP
