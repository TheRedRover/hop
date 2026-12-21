#ifndef HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_L2CAP_TRANSPORT_HPP
#define HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_L2CAP_TRANSPORT_HPP

#include "hop/configurator/transport.hpp"
#include "hop/transport/ble/address.hpp"
#include <chrono>
#include <cstddef>
#include <memory>

namespace hop::configurator {

/** The Linux transport: an LE L2CAP socket connected to the HOP PSM of a device. */
class L2capTransport final : public Transport {
  public:
    /**
     * Connect to the HOP PSM of the device at a public address, waiting up to the timeout.
     *
     * @param address Public Bluetooth address of the device.
     * @param timeout Maximum wait for the socket to connect.
     * @param error Set to -ETIMEDOUT if the device does not answer in time, or to another
     *              negative errno.
     */
    [[nodiscard]]
    static std::unique_ptr<L2capTransport> create(const hop::transport::ble::Address& address,
                                                  std::chrono::milliseconds timeout, int& error);

    /**
     * Take ownership of a connected blocking packet socket.
     *
     * @param fd Connected socket to close on destruction.
     * @param send_mtu The largest packet the device accepts.
     * @param receive_mtu The largest packet the local socket accepts.
     */
    explicit L2capTransport(int fd, std::uint16_t send_mtu, std::uint16_t receive_mtu);

    /** Close the connected L2CAP socket. */
    ~L2capTransport() override;

    L2capTransport(const L2capTransport&) = delete;
    L2capTransport& operator=(const L2capTransport&) = delete;

    /** Send one complete packet on the blocking socket. */
    [[nodiscard]]
    int send_packet(std::span<const std::uint8_t> packet) override;

    /** Wait for one packet and return -EMSGSIZE if the kernel truncated it. */
    [[nodiscard]]
    int receive_packet(std::span<std::uint8_t> buffer, std::chrono::milliseconds timeout) override;

    /** The send MTU, so that TLS splits its flights to fit it. */
    [[nodiscard]]
    std::size_t max_packet_size() const override;

    /** The negotiated local receive MTU. */
    std::size_t receive_mtu() const override {
        return m_receive_mtu;
    }

  private:
    int m_fd;
    std::uint16_t m_send_mtu;
    std::uint16_t m_receive_mtu;
};

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_L2CAP_TRANSPORT_HPP
