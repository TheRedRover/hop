#include "hop/security/setup_secret.hpp"
#include <array>
#include <cerrno>
#include <charconv>
#include <fcntl.h>
#include <openssl/crypto.h>
#include <unistd.h>

namespace hop::security {

std::optional<Secret> parse_setup_secret(std::string_view hex) {
    if (!is_valid_setup_secret_format(hex)) {
        return std::nullopt;
    }

    // Decode straight into the secret, so the key never sits in a temporary buffer.
    Secret secret(SETUP_SECRET_LENGTH);
    auto bytes = secret.bytes();
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const char* first = hex.data() + i * 2;
        std::from_chars(first, first + 2, bytes[i], 16);
    }

    return secret;
}

std::optional<Secret> read_setup_secret(const char* path, int& error) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        error = -errno;
        return std::nullopt;
    }

    // Read into a fixed buffer rather than a stream, so no copy of the secret stays behind.
    std::array<char, 128> text{};
    const ssize_t length = read(fd, text.data(), text.size());
    error = length < 0 ? -errno : 0;
    close(fd);

    std::string_view line(text.data(), length > 0 ? static_cast<std::size_t>(length) : 0);
    line = line.substr(0, line.find_first_of("\r\n"));

    auto secret = parse_setup_secret(line);
    OPENSSL_cleanse(text.data(), text.size());
    if (!secret && error == 0) {
        error = -EINVAL;
    }

    return secret;
}

} // namespace hop::security
