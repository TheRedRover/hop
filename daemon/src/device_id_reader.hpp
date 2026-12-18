#ifndef HOP_DAEMON_SRC_DEVICE_ID_READER_HPP
#define HOP_DAEMON_SRC_DEVICE_ID_READER_HPP

#include "hop/device/device_id.hpp"
#include <istream>
#include <optional>
#include <string>

namespace hop {

/** Accept exactly one valid device ID with an optional trailing newline. */
[[nodiscard]]
inline std::optional<std::string> read_device_id(std::istream& input) {
    std::string id;
    if (!std::getline(input, id) || !device::is_valid_id(id)) {
        return std::nullopt;
    }

    if (!input.eof() && (input.peek() != std::char_traits<char>::eof() || input.bad())) {
        return std::nullopt;
    }

    return id;
}

} // namespace hop

#endif // HOP_DAEMON_SRC_DEVICE_ID_READER_HPP
