#ifndef HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_L2CAP_TRANSPORT_HPP
#define HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_L2CAP_TRANSPORT_HPP

#include "hop/configurator/transport.hpp"
#include <chrono>
#include <memory>
#include <string_view>

namespace hop::configurator {

/** The Linux transport: an LE L2CAP socket connected to the HOP PSM of a device. */
class L2capTransport final : public Transport {
  public:
    /**
     * Connect to the HOP PSM of the device at an address such as B8:27:EB:D6:41:8F, waiting
     * up to the timeout.
     *
     * @param error Set to -EINVAL for a malformed address, -ETIMEDOUT if the device does not
     *              answer in time, or another negative errno.
     */
    [[nodiscard]]
    static std::unique_ptr<L2capTransport> create(std::string_view address,
                                                  std::chrono::milliseconds timeout, int& error);

    /** Take ownership of a connected blocking packet socket. */
    explicit L2capTransport(int fd);
    ~L2capTransport() override;

    L2capTransport(const L2capTransport&) = delete;
    L2capTransport& operator=(const L2capTransport&) = delete;

    [[nodiscard]]
    int send_packet(std::span<const std::uint8_t> packet) override;

    [[nodiscard]]
    int receive_packet(std::span<std::uint8_t> buffer, std::chrono::milliseconds timeout) override;

  private:
    int m_fd;
};

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_INCLUDE_HOP_CONFIGURATOR_L2CAP_TRANSPORT_HPP
