#ifndef HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_TLS_TRANSPORT_HPP
#define HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_TLS_TRANSPORT_HPP

#include "hop/configurator/transport.hpp"
#include "hop/security/secret.hpp"
#include "hop/security/tls_session.hpp"
#include <chrono>
#include <memory>
#include <string_view>

namespace hop::configurator {

/**
 * A transport that runs TLS over another transport.
 *
 * Each packet sent through it becomes one encrypted record, and each packet it returns is one
 * decrypted record, so a Client on top works unchanged.
 */
class TlsTransport final : public Transport {
  public:
    /**
     * Run the TLS handshake with the device over the channel.
     *
     * @param device_id The ID the device expects as the PSK identity.
     * @param psk The setup secret of the device.
     * @param error Set to -EPROTO if the handshake fails, for example with a wrong secret,
     *              -ETIMEDOUT if the device does not finish it in time, or the channel error.
     */
    [[nodiscard]]
    static std::unique_ptr<TlsTransport> create(std::unique_ptr<Transport> channel,
                                                std::string_view device_id,
                                                const security::Secret& psk,
                                                std::chrono::milliseconds timeout, int& error);

    [[nodiscard]]
    int send_packet(std::span<const std::uint8_t> packet) override;

    [[nodiscard]]
    int receive_packet(std::span<std::uint8_t> buffer, std::chrono::milliseconds timeout) override;

  private:
    using Deadline = std::chrono::steady_clock::time_point;

    TlsTransport(std::unique_ptr<Transport> channel, std::unique_ptr<security::TlsSession> session);

    /** Send the bytes the session has queued for the device, if any. */
    [[nodiscard]]
    int send_outgoing();

    /** Wait for one packet from the device and pass it to the session. */
    [[nodiscard]]
    int receive_into_session(Deadline deadline);

    std::unique_ptr<Transport> m_channel;
    std::unique_ptr<security::TlsSession> m_session;
};

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_TLS_TRANSPORT_HPP
