#ifndef HOP_LIB_INCLUDE_HOP_CONFIGURATOR_TRANSPORT_HPP
#define HOP_LIB_INCLUDE_HOP_CONFIGURATOR_TRANSPORT_HPP

#include "hop/transport/packet_sink.hpp"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>

namespace hop::configurator {

/**
 * A connected packet channel to one device. Calls block, so the user interface runs them off its
 * main thread.
 */
class Transport : public hop::transport::PacketSink {
  public:
    /** The largest packet the device can send, so that a buffer of this size holds any packet. */
    [[nodiscard]]
    virtual std::size_t max_receive_size() const = 0;

    /**
     * Wait for one packet from the device.
     *
     * @param buffer Receives the packet.
     * @param timeout The longest wait.
     * @return The packet length, -ETIMEDOUT if no packet arrived in time, -ECONNRESET if the
     *         device closed the channel, -EMSGSIZE if the packet does not fit the buffer, or
     *         another negative errno.
     */
    [[nodiscard]]
    virtual int receive_packet(std::span<std::uint8_t> buffer,
                               std::chrono::milliseconds timeout) = 0;
};

} // namespace hop::configurator

#endif // HOP_LIB_INCLUDE_HOP_CONFIGURATOR_TRANSPORT_HPP
