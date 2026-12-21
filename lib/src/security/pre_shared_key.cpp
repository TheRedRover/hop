#include "hop/security/pre_shared_key.hpp"
#include "hop/detail/validation.hpp"
#include "hop/security/wipe.hpp"
#include <cerrno>
#include <charconv>
#include <fcntl.h>
#include <unistd.h>

namespace hop::security {

namespace {

inline constexpr std::string_view HEX_DIGITS = "0123456789abcdefABCDEF";

} // namespace

std::optional<PreSharedKey> PreSharedKey::parse(std::string_view hex) {
    if (!detail::matches_format(hex, LENGTH * 2, HEX_DIGITS)) {
        return std::nullopt;
    }

    // Decode straight into the buffer that the destructor wipes, two hex digits per byte.
    PreSharedKey key;

    for (std::size_t index = 0; index < LENGTH; ++index) {
        const char* first = hex.data() + index * 2;
        std::from_chars(first, first + 2, key.m_bytes[index], 16);
    }

    return key;
}

std::optional<PreSharedKey> PreSharedKey::read_file(const char* path, int& error) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        error = -errno;
        return std::nullopt;
    }

    // Read into a fixed buffer rather than a string, so the hex text can be wiped afterwards.
    std::array<char, 128> text{};
    const ssize_t length = read(fd, text.data(), text.size());
    const int read_error = errno;
    close(fd);

    if (length < 0) {
        error = -read_error;
        return std::nullopt;
    }

    // The key is the first line. Anything after a line ending is ignored.
    std::string_view line(text.data(), static_cast<std::size_t>(length));
    const std::size_t line_end = line.find_first_of("\r\n");

    if (line_end != std::string_view::npos) {
        line = line.substr(0, line_end);
    }

    auto key = parse(line);
    wipe_memory(text.data(), text.size());

    if (!key.has_value()) {
        error = -EINVAL;
        return std::nullopt;
    }

    error = 0;
    return key;
}

PreSharedKey::~PreSharedKey() {
    wipe_memory(m_bytes.data(), m_bytes.size());
}

} // namespace hop::security
