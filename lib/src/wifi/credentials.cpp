#include "hop/wifi/credentials.hpp"
#include "hop/security/secret.hpp"
#include <algorithm>

namespace hop::wifi {

Passphrase::Passphrase(std::string_view text) noexcept : m_size(std::min(text.size(), CAPACITY)) {
    std::copy_n(text.begin(), m_size, m_bytes.begin());
}

Passphrase::~Passphrase() {
    security::wipe_memory(m_bytes.data(), m_bytes.size());
}

} // namespace hop::wifi
