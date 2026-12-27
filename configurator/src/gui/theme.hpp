#ifndef HOP_CONFIGURATOR_SRC_GUI_THEME_HPP
#define HOP_CONFIGURATOR_SRC_GUI_THEME_HPP

#include <QRgb>

class QApplication;

/** The colours and the style sheet of the window. */
namespace hop::configurator::gui::theme {

inline constexpr QRgb BACKGROUND    = 0xF5F7FA; ///< Behind the table.
inline constexpr QRgb SURFACE       = 0xFFFFFF; ///< The bars, the table and the fields.
inline constexpr QRgb HEADER        = 0xF9FAFC; ///< The table's header row.
inline constexpr QRgb BORDER        = 0xE1E5EB; ///< Edges of the bars and the table.
inline constexpr QRgb ROW_LINE      = 0xE9EDF2; ///< Lines between rows.
inline constexpr QRgb FIELD_BORDER  = 0xD9DFE7; ///< Edges of fields and plain buttons.
inline constexpr QRgb TEXT          = 0x283444; ///< Ordinary text.
inline constexpr QRgb SOFT_TEXT     = 0x536174; ///< Text that supports other text.
inline constexpr QRgb MUTED_TEXT    = 0x8490A1; ///< Hints, headers and placeholders.
inline constexpr QRgb ICON          = 0x8C98A8; ///< Icons in front of text.
inline constexpr QRgb HOVER         = 0xF0F4FA; ///< A plain button under the pointer.
inline constexpr QRgb ACCENT        = 0x2864D9; ///< The main button, focused fields and the logo.
inline constexpr QRgb ACCENT_DARK   = 0x2056BE; ///< The main button under the pointer.
inline constexpr QRgb ACCENT_FADED  = 0xA9C1EE; ///< The main button when it does not work now.
inline constexpr QRgb LINK          = 0x3265C9; ///< Buttons that look like links.
inline constexpr QRgb SELECTION     = 0xEEF3FC; ///< Selected rows.
inline constexpr QRgb FOUND         = 0x23AB73; ///< The dot of a device in range.
inline constexpr QRgb FOUND_HALO    = 0xE0F2EB; ///< The ring around the scanning dot.
inline constexpr QRgb NOT_FOUND     = 0xC6CED9; ///< The dot of a device out of range.
inline constexpr QRgb SUCCESS       = 0x18815A; ///< A configured device.
inline constexpr QRgb BUSY          = 0x316BD5; ///< A running attempt.
inline constexpr QRgb DANGER        = 0xC64747; ///< A failed attempt.
inline constexpr QRgb DANGER_HOVER  = 0xCF4848; ///< The trash can under the pointer.
inline constexpr QRgb DANGER_TINT   = 0xFFF0F0; ///< Behind it.
inline constexpr QRgb WAITING       = 0x8A96A6; ///< A queued or cancelled attempt.
inline constexpr QRgb BADGE         = 0xE7EBF1; ///< Behind the device count.
inline constexpr QRgb BADGE_TEXT    = 0x647184; ///< The device count.
inline constexpr QRgb DISABLED_TEXT = 0xB4BCC8; ///< A button that does not work now.

/** Give the application the Fusion style, a light palette from these colours and the sheet. */
void apply(QApplication& application);

} // namespace hop::configurator::gui::theme

#endif // HOP_CONFIGURATOR_SRC_GUI_THEME_HPP
