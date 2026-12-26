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
 * found, at the address the scanner saw. Once a channel's socket closes, whether the channel
 * opened or not, it drops the BLE link too, which BlueZ would otherwise keep.
 */
class BluezChannelOpener final : public ChannelOpener {
  public:
    /**
     * Open channels to the devices the scanner finds.
     *
     * @param scanner Knows the address of each device and drops links. It must outlive the
     *                opener and every channel it opens.
     * @param connect_timeout The longest wait for a device to accept a channel.
     */
    explicit BluezChannelOpener(
        BluezScanner& scanner, std::chrono::milliseconds connect_timeout = std::chrono::seconds(10))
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
    BluezScanner& m_scanner;
    std::chrono::milliseconds m_connect_timeout;
};

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_SRC_BLUEZ_CHANNEL_OPENER_HPP
