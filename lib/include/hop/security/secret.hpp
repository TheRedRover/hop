#ifndef HOP_LIB_INCLUDE_HOP_SECURITY_SECRET_HPP
#define HOP_LIB_INCLUDE_HOP_SECURITY_SECRET_HPP

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace hop::security {

/** Overwrite memory that held a secret, in a way the compiler cannot optimise away. */
void wipe_memory(void* data, std::size_t size) noexcept;

/**
 * Sensitive bytes, such as a key, that are wiped with OPENSSL_cleanse when released.
 *
 * The size is fixed, so the bytes are never reallocated and never left behind in old memory.
 * A secret can be moved but not copied.
 */
class Secret {
  public:
    /** Allocate the given number of zero bytes. */
    explicit Secret(std::size_t size = 0);

    /** Wipe the owned bytes before freeing the allocation. */
    ~Secret();

    /** Transfer the allocation without copying its contents. */
    Secret(Secret&& other) noexcept;

    /** Wipe the previous secret before taking ownership of the new one. */
    Secret& operator=(Secret&& other) noexcept;

    Secret(const Secret&) = delete;
    Secret& operator=(const Secret&) = delete;

    /** Borrow writable storage to fill the secret in place. */
    [[nodiscard]]
    std::span<std::uint8_t> bytes() noexcept;

    /** Borrow the secret bytes without making another copy. */
    [[nodiscard]]
    std::span<const std::uint8_t> bytes() const noexcept;

  private:
    /** Wipe and free the bytes, leaving an empty secret. */
    void release() noexcept;

    std::unique_ptr<std::uint8_t[]> m_data;
    std::size_t m_size = 0;
};

} // namespace hop::security

#endif // HOP_LIB_INCLUDE_HOP_SECURITY_SECRET_HPP
