#include "hop/transport/ble/address.hpp"
#include <charconv>
#include <cstddef>
#include <format>

namespace hop::transport::ble {
namespace {

// Two hex digits and a colon per byte, without a colon after the last one.
constexpr std::size_t TEXT_LENGTH = 6 * 3 - 1;

} // namespace

std::optional<Address> parse_address(std::string_view text) {
    if (text.size() != TEXT_LENGTH) {
        return std::nullopt;
    }

    Address address{};
    for (std::size_t i = 0; i < address.bytes.size(); ++i) {
        // Each byte takes three characters: two digits and a colon.
        const char* first       = text.data() + i * 3;
        const auto [end, error] = std::from_chars(first, first + 2, address.bytes[i], 16);
        if (error != std::errc{} || end != first + 2) {
            return std::nullopt;
        }

        const bool last = i + 1 == address.bytes.size();
        if (!last && first[2] != ':') {
            return std::nullopt;
        }
    }

    return address;
}

std::string format_address(const Address& address) {
    const auto& b = address.bytes;
    return std::format("{:02X}:{:02X}:{:02X}:{:02X}:{:02X}:{:02X}", b[0], b[1], b[2], b[3], b[4],
                       b[5]);
}

} // namespace hop::transport::ble
