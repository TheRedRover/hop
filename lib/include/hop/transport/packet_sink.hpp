#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_PACKET_SINK_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_PACKET_SINK_HPP

#include <cstdint>
#include <span>

namespace hop::transport {

/** Sends packets to the peer: a socket, a platform channel or a test. */
class PacketSink {
  public:
    virtual ~PacketSink() = default;

    /**
     * Send one packet.
     *
     * @return 0 or a negative errno.
     */
    [[nodiscard]]
    virtual int send_packet(std::span<const std::uint8_t> packet) = 0;
};

} // namespace hop::transport

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_PACKET_SINK_HPP
