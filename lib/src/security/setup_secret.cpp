#include "hop/security/setup_secret.hpp"
#include <charconv>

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

} // namespace hop::security
