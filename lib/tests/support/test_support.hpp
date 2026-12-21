#ifndef HOP_LIB_TESTS_SUPPORT_TEST_SUPPORT_HPP
#define HOP_LIB_TESTS_SUPPORT_TEST_SUPPORT_HPP

#include "hop/security/device_key.hpp"
#include "hop/security/setup_secret.hpp"
#include "hop/security/tls_session.hpp"
#include "hop/transport/packet_sink.hpp"
#include <cstdint>
#include <deque>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/** Keys and packet helpers that the TLS tests of libhop, the configurator and the daemon share. */
namespace hop::test {

using Packet = std::vector<std::uint8_t>;

inline constexpr std::string_view DEVICE_ID = "A7F3B291";
inline constexpr std::string_view SECRET_HEX =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
/** The same secret with the last bit flipped. */
inline constexpr std::string_view OTHER_SECRET_HEX =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1e";

/** Build a device key from a device ID and a setup secret in hex. */
inline security::DeviceKey make_key(std::string_view device_id = DEVICE_ID,
                                    std::string_view secret_hex = SECRET_HEX) {
    return security::DeviceKey{std::string(device_id),
                               std::move(*security::parse_setup_secret(secret_hex))};
}

/** View text as bytes. */
inline std::span<const std::uint8_t> bytes_of(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

/** Collects the packets a TLS session sends, in order. */
class Outbox final : public transport::PacketSink {
  public:
    /** Copy the packet into the queue for later delivery. */
    int send_packet(std::span<const std::uint8_t> packet) override {
        packets.emplace_back(packet.begin(), packet.end());
        return 0;
    }

    /** Return the packet limit chosen for this test. */
    [[nodiscard]]
    std::size_t max_packet_size() const override {
        return limit;
    }

    /** Hand every collected packet to another session. */
    void deliver_to(security::TlsSession& peer) {
        for (const Packet& packet : packets) {
            peer.receive(packet);
        }

        packets.clear();
    }

    std::deque<Packet> packets;
    /** The largest packet the peer accepts. */
    std::size_t limit = std::numeric_limits<std::size_t>::max();
};

} // namespace hop::test

#endif // HOP_LIB_TESTS_SUPPORT_TEST_SUPPORT_HPP
