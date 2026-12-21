#ifndef HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_TLS_TRANSPORT_HPP
#define HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_TLS_TRANSPORT_HPP

#include "hop/configurator/transport.hpp"
#include "hop/security/device_key.hpp"
#include "hop/security/tls_session.hpp"
#include <chrono>
#include <memory>
#include <vector>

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
     * @param channel Transport owned by the TLS session wrapper.
     * @param key The ID and setup secret of the device.
     * @param timeout Total receive budget for the handshake.
     * @param error Set to -EPROTO if the handshake fails, for example with a wrong secret,
     *              -ETIMEDOUT if the device does not finish it in time, or the channel error.
     */
    [[nodiscard]]
    static std::unique_ptr<TlsTransport> create(std::unique_ptr<Transport> channel,
                                                const security::DeviceKey& key,
                                                std::chrono::milliseconds timeout, int& error);

    /** Encrypt and send one plaintext packet as a single TLS record. */
    [[nodiscard]]
    int send_packet(std::span<const std::uint8_t> packet) override;

    /** Wait for one decrypted record using a single deadline across all fragments. */
    [[nodiscard]]
    int receive_packet(std::span<std::uint8_t> buffer, std::chrono::milliseconds timeout) override;

    /** The largest plaintext packet that fits in one TLS record. */
    std::size_t max_packet_size() const override {
        return MAX_PLAINTEXT_SIZE;
    }

    /** Incoming plaintext is also limited to one TLS record. */
    std::size_t receive_mtu() const override {
        return MAX_PLAINTEXT_SIZE;
    }

  private:
    static constexpr std::size_t MAX_PLAINTEXT_SIZE = 16 * 1024;
    using Deadline = std::chrono::steady_clock::time_point;

    /** Take ownership of the channel and reserve space for one incoming packet. */
    explicit TlsTransport(std::unique_ptr<Transport> channel);

    /** Wait for one packet from the device and pass it to the session. */
    [[nodiscard]]
    int receive_into_session(Deadline deadline);

    std::unique_ptr<Transport> m_channel;
    std::vector<std::uint8_t> m_packet;
    /** Sends through the channel, so it is declared after it and destroyed first. */
    std::unique_ptr<security::TlsSession> m_session;
};

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_TLS_TRANSPORT_HPP
