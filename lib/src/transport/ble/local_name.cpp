#include "hop/transport/ble/local_name.hpp"
#include "hop/device/device_id.hpp"

namespace hop::transport::ble {

std::optional<std::string> make_local_name(std::string_view id) {
    if (!device::is_valid_id(id)) {
        return std::nullopt;
    }

    std::string name(LOCAL_NAME_PREFIX);
    name.append(id);
    return name;
}

} // namespace hop::transport::ble
