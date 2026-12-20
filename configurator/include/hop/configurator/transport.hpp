#ifndef HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_TRANSPORT_HPP
#define HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_TRANSPORT_HPP

#include <chrono>
#include <cstdint>
#include <span>

namespace hop::configurator {

/**
 * A connected packet channel to one device.
 *
 * Each platform supplies its own: a socket on Linux, a BluetoothSocket on Android. Calls block,
 * so a UI runs them off its main thread.
 */
class Transport {
  public:
    virtual ~Transport() = default;

    /**
     * Send one packet.
     *
     * @return 0 or a negative errno.
     */
    [[nodiscard]]
    virtual int send_packet(std::span<const std::uint8_t> packet) = 0;

    /**
     * Wait for one packet.
     *
     * @return The packet length, -ETIMEDOUT if none arrives in time, -ECONNRESET if the device
     *         closed the channel, -EMSGSIZE if the packet does not fit the buffer, or another
     *         negative errno.
     */
    [[nodiscard]]
    virtual int receive_packet(std::span<std::uint8_t> buffer,
                               std::chrono::milliseconds timeout) = 0;
};

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_TRANSPORT_HPP
