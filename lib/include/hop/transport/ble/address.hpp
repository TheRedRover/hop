#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_ADDRESS_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_ADDRESS_HPP

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace hop::transport::ble {

/** A Bluetooth device address, most significant byte first, as it is written. */
struct Address {
    std::array<std::uint8_t, 6> bytes;

    /** Compare all six address bytes. */
    bool operator==(const Address&) const = default;
};

/** Parse an address such as B8:27:EB:D6:41:8F, in either letter case. */
[[nodiscard]]
std::optional<Address> parse_address(std::string_view text);

/** Format an address as B8:27:EB:D6:41:8F. */
[[nodiscard]]
std::string format_address(const Address& address);

} // namespace hop::transport::ble

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_ADDRESS_HPP
