#include "gui/device_view.hpp"
#include "gui/icons.hpp"
#include "gui/theme.hpp"
#include <QColor>
#include <QPainter>

namespace hop::configurator::gui {

void DeviceView::paintEvent(QPaintEvent* event) {
    QTableView::paintEvent(event);
    if (model() == nullptr || model()->rowCount() > 0) {
        return;
    }

    // An icon, a bold line and a hint, centred a little above the middle.
    QPainter painter(viewport());
    const QRect area = viewport()->rect();
    const int top    = area.center().y() - 50;

    constexpr int ICON_SIZE = 32;
    painter.drawPixmap(QRect(area.center().x() - ICON_SIZE / 2, top, ICON_SIZE, ICON_SIZE),
                       icon_pixmap(QStringLiteral("cpu"), theme::NOT_FOUND, ICON_SIZE));

    QFont title = font();
    title.setPointSizeF(title.pointSizeF() + 1.5);
    title.setWeight(QFont::DemiBold);
    painter.setFont(title);
    painter.setPen(QColor(theme::SOFT_TEXT));
    const QRect title_rect(area.left(), top + ICON_SIZE + 12, area.width(), 24);
    painter.drawText(title_rect, Qt::AlignCenter, QStringLiteral("No devices yet"));

    painter.setFont(font());
    painter.setPen(QColor(theme::MUTED_TEXT));
    painter.drawText(title_rect.translated(0, 24), Qt::AlignCenter,
                     QStringLiteral("Open an inventory, add a device, or wait for the scan."));
}

} // namespace hop::configurator::gui
