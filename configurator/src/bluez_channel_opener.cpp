#include "bluez_channel_opener.hpp"
#include "l2cap_transport.hpp"
#include <cerrno>
#include <optional>
#include <string>
#include <utility>

namespace hop::configurator {

std::unique_ptr<Transport> BluezChannelOpener::open(std::string_view device_id,
                                                    std::stop_token stop, int& error) {
    const std::optional<hop::transport::ble::Address> address =
        m_scanner.address_of(std::string(device_id));
    if (!address.has_value()) {
        error = -EHOSTDOWN;
        return nullptr;
    }

    // BlueZ keeps the link after the socket closes, even when the connect was refused, so the
    // transport drops it then. Nothing more can be done if BlueZ refuses.
    auto release = [&scanner = m_scanner, id = std::string(device_id)] {
        [[maybe_unused]]
        const int released = scanner.disconnect(id);
    };

    return L2capTransport::create(*address, m_connect_timeout, stop, std::move(release), error);
}

} // namespace hop::configurator
