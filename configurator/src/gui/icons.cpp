#include "gui/icons.hpp"
#include <QBuffer>
#include <QColor>
#include <QFile>
#include <QGuiApplication>
#include <QHash>
#include <QImageReader>

namespace hop::configurator::gui {

QPixmap icon_pixmap(const QString& name, QRgb colour, int size) {
    // Only the GUI thread paints, so the cache needs no lock.
    static QHash<QString, QPixmap> cache;

    const QString key =
        QStringLiteral("%1 %2 %3").arg(name, QColor(colour).name(), QString::number(size));
    const auto cached = cache.constFind(key);
    if (cached != cache.constEnd()) {
        return *cached;
    }

    QFile file(QStringLiteral(":/icons/%1.svg").arg(name));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }

    // The icons draw in currentColor, which takes the requested colour here.
    QByteArray svg = file.readAll();
    svg.replace("currentColor", QColor(colour).name().toLatin1());

    // Rendered at the screen's pixel density, so the lines stay sharp on HiDPI screens.
    const qreal ratio = qApp != nullptr ? qApp->devicePixelRatio() : 1.0;
    QBuffer buffer(&svg);
    QImageReader reader(&buffer, "svg");
    reader.setScaledSize(QSize(size, size) * ratio);

    QPixmap pixmap = QPixmap::fromImage(reader.read());
    pixmap.setDevicePixelRatio(ratio);
    cache.insert(key, pixmap);
    return pixmap;
}

QIcon line_icon(const QString& name, QRgb colour, QRgb disabled_colour) {
    QIcon icon;
    for (const int size : {16, 24, 32}) {
        icon.addPixmap(icon_pixmap(name, colour, size), QIcon::Normal);
        icon.addPixmap(icon_pixmap(name, disabled_colour, size), QIcon::Disabled);
    }

    return icon;
}

} // namespace hop::configurator::gui
