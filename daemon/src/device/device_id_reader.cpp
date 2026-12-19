#include "device/device_id_reader.hpp"
#include "hop/device/device_id.hpp"
#include <array>
#include <istream>
#include <string_view>

namespace hop::daemon::device {

std::optional<std::string> read_device_id(std::istream& input) {
    // Bound the read even if the input has no newline.
    std::array<char, hop::device::DEVICE_ID_LENGTH> buffer;
    if (!input.read(buffer.data(), buffer.size())) {
        return std::nullopt;
    }

    const std::string_view id(buffer.data(), buffer.size());
    if (!hop::device::is_valid_id(id)) {
        return std::nullopt;
    }

    auto next = input.peek();
    if (next == '\n') {
        input.get();
        next = input.peek();
    }

    if (next != std::char_traits<char>::eof() || input.bad()) {
        return std::nullopt;
    }

    return std::string(id);
}

} // namespace hop::daemon::device
