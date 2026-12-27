#include "ble/send_buffer.hpp"
#include <algorithm>
#include <cerrno>
#include <sys/socket.h>

namespace hop::daemon::ble {

// An empty packet limit would never let a byte out.
SendBuffer::SendBuffer(std::size_t max_packet, std::size_t capacity)
    : m_max_packet(std::max<std::size_t>(max_packet, 1)), m_capacity(capacity) {}

int SendBuffer::append(std::span<const std::uint8_t> bytes) {
    if (bytes.size() > m_capacity - m_bytes.size()) {
        return -ENOBUFS;
    }

    m_bytes.insert(m_bytes.end(), bytes.begin(), bytes.end());
    return 0;
}

int SendBuffer::send(int fd) {
    while (!m_bytes.empty()) {
        const std::size_t size = std::min(m_max_packet, m_bytes.size());
        const ssize_t sent     = ::send(fd, m_bytes.data(), size, MSG_DONTWAIT | MSG_NOSIGNAL);
        if (sent < 0) {
            // A full socket is no failure: the rest waits until it has room again.
            return errno == EAGAIN || errno == EINTR ? 0 : -errno;
        }

        m_bytes.erase(m_bytes.begin(), m_bytes.begin() + sent);
    }

    return 0;
}

bool SendBuffer::empty() const noexcept {
    return m_bytes.empty();
}

void SendBuffer::clear() noexcept {
    m_bytes.clear();
}

} // namespace hop::daemon::ble
