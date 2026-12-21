#include "hop/security/wipe.hpp"
#include <openssl/crypto.h>

namespace hop::security {

void wipe_memory(void* data, std::size_t size) noexcept {
    OPENSSL_cleanse(data, size);
}

} // namespace hop::security
