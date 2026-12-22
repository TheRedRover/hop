#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_PACKET_SINK_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_PACKET_SINK_HPP

#include <cstddef>
#include <cstdint>
#include <span>

namespace hop::transport {

/** Sends packets to the peer: a socket, a platform channel or a test. */
class PacketSink {
  public:
    /** Release the concrete packet sink through its interface. */
    virtual ~PacketSink() = default;

    /**
     * Send one packet.
     *
     * @param packet The bytes to send, at most max_packet_size() of them.
     * @return 0 or a negative errno.
     */
    [[nodiscard]]
    virtual int send_packet(std::span<const std::uint8_t> packet) = 0;

    /** The largest packet the peer accepts, at least 1. Without a limit, the largest size_t. */
    [[nodiscard]]
    virtual std::size_t max_packet_size() const = 0;
};

} // namespace hop::transport

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_PACKET_SINK_HPP
