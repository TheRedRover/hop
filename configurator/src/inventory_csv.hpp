#ifndef HOP_CONFIGURATOR_SRC_INVENTORY_CSV_HPP
#define HOP_CONFIGURATOR_SRC_INVENTORY_CSV_HPP

#include "hop/configurator/inventory.hpp"
#include <optional>
#include <string_view>
#include <vector>

namespace hop::configurator {

/** The first line of an inventory file. Each next row names one device and its key in hex. */
inline constexpr std::string_view INVENTORY_HEADER = "device_id,psk";

/**
 * Read an inventory file, as a spreadsheet program exports it.
 *
 * @param text The whole file. It holds keys, so wipe it after the call.
 * @return One entry per non-empty row, invalid ones included so that they can be shown and
 *         fixed, or std::nullopt if the file does not start with INVENTORY_HEADER.
 */
[[nodiscard]]
std::optional<std::vector<InventoryEntry>> read_inventory_csv(std::string_view text);

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_SRC_INVENTORY_CSV_HPP
