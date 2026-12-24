#include "inventory_csv.hpp"
#include <cstddef>

namespace hop::configurator {
namespace {

// Spreadsheet programs often start a UTF-8 file with a byte order mark.
inline constexpr std::string_view UTF8_BYTE_ORDER_MARK = "\xEF\xBB\xBF";

// Spaces around a row, and the carriage return of a Windows line ending.
inline constexpr std::string_view SPACES = " \t\r";

/** Return the text without surrounding spaces. */
std::string_view trim(std::string_view text) {
    const std::size_t begin = text.find_first_not_of(SPACES);
    if (begin == std::string_view::npos) {
        return {};
    }

    return text.substr(begin, text.find_last_not_of(SPACES) - begin + 1);
}

/** Remove the first line from the text and return it without its newline. */
std::string_view take_line(std::string_view& text) {
    const std::size_t end       = text.find('\n');
    const std::string_view line = text.substr(0, end);
    text                        = end == std::string_view::npos ? "" : text.substr(end + 1);
    return line;
}

} // namespace

std::optional<std::vector<InventoryEntry>> read_inventory_csv(std::string_view text) {
    if (text.starts_with(UTF8_BYTE_ORDER_MARK)) {
        text.remove_prefix(UTF8_BYTE_ORDER_MARK.size());
    }

    // The header tells an inventory from any other CSV file, such as one full of passwords.
    if (trim(take_line(text)) != INVENTORY_HEADER) {
        return std::nullopt;
    }

    std::vector<InventoryEntry> entries;
    while (!text.empty()) {
        const std::string_view row = trim(take_line(text));
        if (row.empty()) {
            continue;
        }

        // Without exactly two fields it is unclear which field is the key, so drop the key.
        const std::size_t comma = row.find(',');
        if (comma == std::string_view::npos || row.find(',', comma + 1) != std::string_view::npos) {
            entries.push_back(make_entry(row.substr(0, comma), {}));
            continue;
        }

        entries.push_back(make_entry(row.substr(0, comma), row.substr(comma + 1)));
    }

    return entries;
}

} // namespace hop::configurator
