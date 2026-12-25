#include "hop/configurator/channel_opener.hpp"
#include "hop/configurator/tls_transport.hpp"
#include <utility>

namespace hop::configurator {

Connect make_connect(ChannelOpener& opener, hop::security::TlsCredentials credentials,
                     std::chrono::milliseconds handshake_timeout) {
    return [&opener, credentials = std::move(credentials),
            handshake_timeout](std::stop_token stop, int& error) -> std::unique_ptr<Transport> {
        std::unique_ptr<Transport> channel = opener.open(credentials.device_id, stop, error);
        if (!channel) {
            return nullptr;
        }

        return TlsTransport::create(std::move(channel), credentials, handshake_timeout, error);
    };
}

} // namespace hop::configurator
