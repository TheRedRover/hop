#include "bluez_channel_opener.hpp"
#include "l2cap_transport.hpp"
#include <cerrno>
#include <optional>
#include <string>

namespace hop::configurator {

std::unique_ptr<Transport> BluezChannelOpener::open(std::string_view device_id,
                                                    std::stop_token stop, int& error) {
    const std::optional<hop::transport::ble::Address> address =
        m_scanner.address_of(std::string(device_id));
    if (!address.has_value()) {
        error = -EHOSTDOWN;
        return nullptr;
    }

    return L2capTransport::create(*address, m_connect_timeout, stop, error);
}

} // namespace hop::configurator
