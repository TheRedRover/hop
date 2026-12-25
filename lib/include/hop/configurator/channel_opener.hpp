#ifndef HOP_LIB_INCLUDE_HOP_CONFIGURATOR_CHANNEL_OPENER_HPP
#define HOP_LIB_INCLUDE_HOP_CONFIGURATOR_CHANNEL_OPENER_HPP

#include "hop/configurator/attempt.hpp"
#include "hop/configurator/transport.hpp"
#include "hop/security/tls_session.hpp"
#include <chrono>
#include <memory>
#include <stop_token>
#include <string_view>

namespace hop::configurator {

/**
 * Opens a raw link to the device that advertises a given ID. Each platform implements it with
 * its own Bluetooth stack, and everything above the link is shared. Several attempts may open
 * links at once, so implementations must be thread-safe.
 */
class ChannelOpener {
  public:
    /** Release the opener through this interface. */
    virtual ~ChannelOpener() = default;

    /**
     * Find the device and open a link to it.
     *
     * @param device_id The ID that the device advertises in its name.
     * @param stop Gives up soon after it is triggered, with -ECANCELED.
     * @param error Set when no link is returned.
     * @return The link, or nullptr if error is set.
     */
    [[nodiscard]]
    virtual std::unique_ptr<Transport> open(std::string_view device_id, std::stop_token stop,
                                            int& error) = 0;
};

/**
 * Build the Connect for one device: open a raw link to it, then run the TLS handshake over the
 * link with the device's key.
 *
 * @param opener Opens the raw links. It must outlive the returned Connect.
 * @param credentials The device ID and its key. The Connect keeps a copy.
 * @param handshake_timeout The longest wait for the TLS handshake on each link.
 * @return The Connect for run_attempt() or AttemptQueue::push().
 */
[[nodiscard]]
Connect make_connect(ChannelOpener& opener, hop::security::TlsCredentials credentials,
                     std::chrono::milliseconds handshake_timeout);

} // namespace hop::configurator

#endif // HOP_LIB_INCLUDE_HOP_CONFIGURATOR_CHANNEL_OPENER_HPP
