#include "hop/security/secret.hpp"
#include <openssl/crypto.h>
#include <utility>

namespace hop::security {

void wipe_memory(void* data, std::size_t size) noexcept {
    OPENSSL_cleanse(data, size);
}

Secret::Secret(std::size_t size) : m_data(std::make_unique<std::uint8_t[]>(size)), m_size(size) {}

Secret::~Secret() {
    release();
}

// A move hands over the pointer, so the bytes are never copied.
Secret::Secret(Secret&& other) noexcept
    : m_data(std::move(other.m_data)), m_size(std::exchange(other.m_size, 0)) {}

Secret& Secret::operator=(Secret&& other) noexcept {
    if (this != &other) {
        release();
        m_data = std::move(other.m_data);
        m_size = std::exchange(other.m_size, 0);
    }

    return *this;
}

std::span<std::uint8_t> Secret::bytes() noexcept {
    return {m_data.get(), m_size};
}

std::span<const std::uint8_t> Secret::bytes() const noexcept {
    return {m_data.get(), m_size};
}

void Secret::release() noexcept {
    if (m_data) {
        wipe_memory(m_data.get(), m_size);
    }

    m_data.reset();
    m_size = 0;
}

} // namespace hop::security
