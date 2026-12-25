#ifndef HOP_CONFIGURATOR_SRC_BLUEZ_CHANNEL_OPENER_HPP
#define HOP_CONFIGURATOR_SRC_BLUEZ_CHANNEL_OPENER_HPP

#include "bluez_scanner.hpp"
#include "hop/configurator/channel_opener.hpp"
#include <chrono>
#include <memory>
#include <stop_token>
#include <string_view>

namespace hop::configurator {

/**
 * The Linux ChannelOpener: connects to the L2CAP channel of a device that the scanner has
 * found, at the address the scanner saw.
 */
class BluezChannelOpener final : public ChannelOpener {
  public:
    /**
     * Open channels to the devices the scanner finds.
     *
     * @param scanner Knows the address of each device. It must outlive the opener.
     * @param connect_timeout The longest wait for a device to accept a channel.
     */
    explicit BluezChannelOpener(
        const BluezScanner& scanner,
        std::chrono::milliseconds connect_timeout = std::chrono::seconds(10))
        : m_scanner(scanner), m_connect_timeout(connect_timeout) {}

    /**
     * Connect to the device's channel.
     *
     * @param device_id The ID the device advertises.
     * @param stop Gives up soon after it is triggered, with -ECANCELED.
     * @param error Set to -EHOSTDOWN if the scanner has not found the device, or to the error of
     *              the connect.
     * @return The channel, or nullptr if error is set.
     */
    [[nodiscard]]
    std::unique_ptr<Transport> open(std::string_view device_id, std::stop_token stop,
                                    int& error) override;

  private:
    const BluezScanner& m_scanner;
    std::chrono::milliseconds m_connect_timeout;
};

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_SRC_BLUEZ_CHANNEL_OPENER_HPP
