#include "hop/wifi/credentials.hpp"
#include "hop/security/secret.hpp"
#include <algorithm>
#include <cerrno>
#include <unistd.h>

namespace hop::wifi {

Passphrase::Passphrase(std::string_view text) noexcept : m_size(std::min(text.size(), CAPACITY)) {
    std::copy_n(text.begin(), m_size, m_bytes.begin());
}

std::optional<Passphrase> Passphrase::read_line(int fd, int& error) {
    Passphrase text;
    error = 0;
    while (text.m_size < CAPACITY) {
        char& byte = text.m_bytes[text.m_size];
        const ssize_t count = read(fd, &byte, 1);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }

            error = -errno;
            return std::nullopt;
        }

        if (count == 0 || byte == '\n') {
            byte = '\0';
            return text;
        }

        ++text.m_size;
    }

    error = -EMSGSIZE;
    return std::nullopt;
}

Passphrase::~Passphrase() {
    security::wipe_memory(m_bytes.data(), m_bytes.size());
}

} // namespace hop::wifi
