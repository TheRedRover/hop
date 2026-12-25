#include "gui/theme.hpp"
#include <QApplication>
#include <QColor>
#include <QPalette>
#include <QString>
#include <QStyleFactory>
#include <utility>

namespace hop::configurator::gui::theme {
namespace {

// The sheet names its colours as @tokens, so each colour is written once, in the header.
constexpr const char* STYLE_SHEET = R"(
QMainWindow, QWidget#central, QDialog { background: @background; }
QDialog { background: @surface; }

QFrame#header { background: @surface; border: none; border-bottom: 1px solid @border; }
QLabel { color: @text; background: transparent; }
QLabel#title { font-size: 16px; font-weight: 600; }
QLabel#hint { color: @muted; }
QLabel#caption { color: @muted; font-size: 11px; }
QLabel#field_label { color: @soft_text; font-size: 12px; }
QLabel#count {
    background: @badge; color: @badge_text; border-radius: 5px; padding: 2px 7px;
    font-size: 11px; font-weight: 500;
}
QFrame#sidebar { background: @surface; border: none; border-left: 1px solid @border; }
QFrame#footer { background: @surface; border: none; border-top: 1px solid @border; }
QFrame#rule { background: @row_line; border: none; }
QLabel#section_title { font-size: 14px; font-weight: 600; }
QLabel#overview_caption { color: @soft_text; font-size: 12px; }
QLabel#overview_count { color: @text; font-size: 12px; font-weight: 500; }
QLabel#footer_text { color: @muted; font-size: 12px; }
QLabel#footer_text[error="true"] { color: @danger; }

QLineEdit, QComboBox {
    background: @surface; color: @text; border: 1px solid @field_border; border-radius: 5px;
    padding: 7px 10px; selection-background-color: @accent; selection-color: white;
}
QLineEdit:focus, QComboBox:focus { border-color: @accent; }
QComboBox::drop-down { border: none; width: 26px; }
QComboBox::down-arrow { image: url(:/icons/chevron-down.svg); width: 14px; height: 14px; }
QComboBox QAbstractItemView {
    background: @surface; border: 1px solid @field_border; outline: none;
    selection-background-color: @selection; selection-color: @text;
}
QTableView QLineEdit { border-radius: 4px; padding: 0 6px; }

QPushButton {
    background: @surface; color: @text; border: 1px solid @field_border; border-radius: 5px;
    padding: 7px 13px;
}
QPushButton:hover { background: @hover; }
QPushButton:pressed { background: @border; }
QPushButton:disabled { color: @disabled_text; }
QPushButton#primary {
    background: @accent; border-color: @accent; color: white; font-weight: 500; padding: 8px 18px;
}
QPushButton#primary:hover { background: @accent_dark; border-color: @accent_dark; }
QPushButton#primary:disabled { background: @accent_faded; border-color: @accent_faded; color: white; }
QPushButton#flat, QPushButton#network { background: transparent; border-color: transparent; }
QPushButton#flat { color: @link; }
QPushButton#flat:hover, QPushButton#network:hover { background: @hover; }

QTableView {
    background: @surface; border: 1px solid @border; border-radius: 5px; outline: none;
    selection-background-color: @selection; selection-color: @text;
}
QTableView::item { border-bottom: 1px solid @row_line; padding-left: 12px; }
QTableView::item:selected { background: @selection; color: @text; }
QHeaderView { background: transparent; border: none; }
QHeaderView::section {
    background: @header; color: @muted; border: none; border-bottom: 1px solid @row_line;
    padding: 10px 12px; font-size: 11px; font-weight: 500;
}
QHeaderView::section:first { border-top-left-radius: 5px; }
QHeaderView::section:last { border-top-right-radius: 5px; }

QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: @field_border; border-radius: 3px; min-height: 24px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }

QToolTip { background: @text; color: white; border: none; padding: 6px; }
)";

/** Return a colour as the sheet writes it. */
QString css(QRgb rgb) {
    return QColor(rgb).name();
}

} // namespace

void apply(QApplication& application) {
    // Fusion draws the same on every desktop, so the sheet and the palette look as designed.
    QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    QPalette palette;
    palette.setColor(QPalette::Window, QColor(BACKGROUND));
    palette.setColor(QPalette::WindowText, QColor(TEXT));
    palette.setColor(QPalette::Base, QColor(SURFACE));
    palette.setColor(QPalette::AlternateBase, QColor(BACKGROUND));
    palette.setColor(QPalette::Text, QColor(TEXT));
    palette.setColor(QPalette::Button, QColor(SURFACE));
    palette.setColor(QPalette::ButtonText, QColor(TEXT));
    palette.setColor(QPalette::Highlight, QColor(SELECTION));
    palette.setColor(QPalette::HighlightedText, QColor(TEXT));
    palette.setColor(QPalette::PlaceholderText, QColor(MUTED_TEXT));
    palette.setColor(QPalette::ToolTipBase, QColor(TEXT));
    palette.setColor(QPalette::ToolTipText, QColor(SURFACE));
    QApplication::setPalette(palette);

    const std::pair<const char*, QRgb> tokens[] = {
        // Longer names first, so @accent does not replace the start of @accent_dark.
        {"@accent_dark", ACCENT_DARK},
        {"@accent_faded", ACCENT_FADED},
        {"@accent", ACCENT},
        {"@background", BACKGROUND},
        {"@badge_text", BADGE_TEXT},
        {"@badge", BADGE},
        {"@border", BORDER},
        {"@danger", DANGER},
        {"@disabled_text", DISABLED_TEXT},
        {"@field_border", FIELD_BORDER},
        {"@header", HEADER},
        {"@hover", HOVER},
        {"@link", LINK},
        {"@muted", MUTED_TEXT},
        {"@row_line", ROW_LINE},
        {"@selection", SELECTION},
        {"@soft_text", SOFT_TEXT},
        {"@surface", SURFACE},
        {"@text", TEXT},
    };

    QString sheet = QString::fromLatin1(STYLE_SHEET);
    for (const auto& [token, rgb] : tokens) {
        sheet.replace(QLatin1String(token), css(rgb));
    }

    application.setStyleSheet(sheet);
}

} // namespace hop::configurator::gui::theme
