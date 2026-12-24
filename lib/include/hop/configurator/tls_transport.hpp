#ifndef HOP_LIB_INCLUDE_HOP_CONFIGURATOR_TLS_TRANSPORT_HPP
#define HOP_LIB_INCLUDE_HOP_CONFIGURATOR_TLS_TRANSPORT_HPP

#include "hop/configurator/transport.hpp"
#include "hop/security/tls_session.hpp"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace hop::configurator {

/**
 * Runs TLS over another transport, so that the Client above it works unchanged.
 *
 * Each packet sent through it becomes one encrypted record, and each packet it returns is one
 * decrypted record.
 */
class TlsTransport final : public Transport {
  public:
    /**
     * Run the handshake with the device over the channel.
     *
     * @param channel Carries the encrypted packets.
     * @param credentials The device ID and the key of that device.
     * @param timeout The longest wait for the whole handshake.
     * @param error Set to -EPROTO if the handshake fails, for example with another key,
     *              -ETIMEDOUT if the device does not finish it in time, or the channel error.
     * @return The transport, or nullptr if error is set.
     */
    [[nodiscard]]
    static std::unique_ptr<TlsTransport> create(std::unique_ptr<Transport> channel,
                                                const hop::security::TlsCredentials& credentials,
                                                std::chrono::milliseconds timeout, int& error);

    TlsTransport(const TlsTransport&)            = delete;
    TlsTransport& operator=(const TlsTransport&) = delete;

    /** Encrypt one message into one record. Return -EMSGSIZE if it does not fit a record. */
    [[nodiscard]]
    int send_packet(std::span<const std::uint8_t> packet) override;

    /** The largest message that fits one record. */
    [[nodiscard]]
    std::size_t max_packet_size() const override {
        return MAX_RECORD_SIZE;
    }

    /** A record from the device holds at most this much plaintext too. */
    [[nodiscard]]
    std::size_t max_receive_size() const override {
        return MAX_RECORD_SIZE;
    }

    /** Wait for one decrypted record, with one deadline for all the packets it takes. */
    [[nodiscard]]
    int receive_packet(std::span<std::uint8_t> buffer, std::chrono::milliseconds timeout) override;

  private:
    /** The plaintext limit of one TLS record. */
    static constexpr std::size_t MAX_RECORD_SIZE = 16 * 1024;

    using Deadline = std::chrono::steady_clock::time_point;

    /** Take the channel and make room for one packet from it. */
    explicit TlsTransport(std::unique_ptr<Transport> channel);

    /** Wait for one packet from the channel and queue it in the session. */
    [[nodiscard]]
    int receive_into_session(Deadline deadline);

    std::unique_ptr<Transport> m_channel;
    std::vector<std::uint8_t> m_packet; // One encrypted packet from the channel.

    // Sends through the channel, so it is declared after it and destroyed first.
    std::unique_ptr<hop::security::TlsSession> m_session;
};

} // namespace hop::configurator

#endif // HOP_LIB_INCLUDE_HOP_CONFIGURATOR_TLS_TRANSPORT_HPP
