#include "device/device_id_reader.hpp"
#include "hop/device/device_id.hpp"
#include <istream>

namespace hop {

std::optional<std::string> read_device_id(std::istream& input) {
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
