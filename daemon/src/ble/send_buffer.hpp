#ifndef HOP_DAEMON_SRC_BLE_SEND_BUFFER_HPP
#define HOP_DAEMON_SRC_BLE_SEND_BUFFER_HPP

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace hop::daemon::ble {

/**
 * Bytes on their way into a non-blocking packet socket. They wait while the socket has no room,
 * as an LE L2CAP socket has none while its peer grants no credits. The bytes form one stream, so
 * the buffer may split them into packets anew.
 */
class SendBuffer {
  public:
    /**
     * Create an empty buffer.
     *
     * @param max_packet The largest packet the socket may send.
     * @param capacity The most bytes that may wait.
     */
    SendBuffer(std::size_t max_packet, std::size_t capacity);

    /** Add bytes after those that wait, or return -ENOBUFS and keep none if they do not fit. */
    [[nodiscard]]
    int append(std::span<const std::uint8_t> bytes);

    /** Send the waiting bytes in packets until none are left or the socket has no room. */
    [[nodiscard]]
    int send(int fd);

    /** Return true if no bytes wait. */
    [[nodiscard]]
    bool empty() const noexcept;

    /** Drop the waiting bytes. */
    void clear() noexcept;

  private:
    std::size_t m_max_packet;
    std::size_t m_capacity;
    std::vector<std::uint8_t> m_bytes;
    std::size_t m_offset = 0; ///< First byte still waiting for the socket.
};

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_SEND_BUFFER_HPP
