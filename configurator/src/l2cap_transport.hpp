#ifndef HOP_CONFIGURATOR_SRC_L2CAP_TRANSPORT_HPP
#define HOP_CONFIGURATOR_SRC_L2CAP_TRANSPORT_HPP

#include "hop/configurator/transport.hpp"
#include "hop/transport/ble/address.hpp"
#include "hop/transport/ble/l2cap.hpp"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>

namespace hop::configurator {

/** The Linux transport: an LE L2CAP socket connected to the HOP channel of one device. */
class L2capTransport final : public Transport {
  public:
    /**
     * Connect to the HOP channel of the device.
     *
     * @param address The public Bluetooth address of the device.
     * @param timeout The longest wait for the device to accept.
     * @param stop Gives up soon after it is triggered.
     * @param on_closed Called once the socket has closed, whether the connect succeeded or not.
     *                  A connect that fails before it has a socket never calls it.
     * @param error Set to -ETIMEDOUT if the device does not answer in time, -ECANCELED if
     *              stopped, or to another negative errno.
     * @return The transport, or nullptr if error is set.
     */
    [[nodiscard]]
    static std::unique_ptr<L2capTransport> create(const hop::transport::ble::Address& address,
                                                  std::chrono::milliseconds timeout,
                                                  const std::stop_token& stop,
                                                  std::function<void()> on_closed, int& error);

    /** Take a connected blocking packet socket. Tests pass one end of a socketpair. */
    L2capTransport(int fd, hop::transport::ble::Mtu mtu, std::function<void()> on_closed = {});

    /** Close the socket, which ends the channel, then call on_closed. */
    ~L2capTransport() override;

    L2capTransport(const L2capTransport&)            = delete;
    L2capTransport& operator=(const L2capTransport&) = delete;

    /** Send one packet, waiting while the device cannot take more. */
    [[nodiscard]]
    int send_packet(std::span<const std::uint8_t> packet) override;

    /** The send MTU, so that TLS splits its flights to fit. */
    [[nodiscard]]
    std::size_t max_packet_size() const override {
        return m_mtu.max_send;
    }

    /** The receive MTU of the socket. */
    [[nodiscard]]
    std::size_t max_receive_size() const override {
        return m_mtu.max_receive;
    }

    /** Wait for one packet. Return -EMSGSIZE if it does not fit the buffer. */
    [[nodiscard]]
    int receive_packet(std::span<std::uint8_t> buffer, std::chrono::milliseconds timeout) override;

  private:
    int m_fd;
    hop::transport::ble::Mtu m_mtu;
    std::function<void()> m_on_closed; // May be empty.
};

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_SRC_L2CAP_TRANSPORT_HPP
