#ifndef HOP_LIB_INCLUDE_HOP_SECURITY_PRE_SHARED_KEY_HPP
#define HOP_LIB_INCLUDE_HOP_SECURITY_PRE_SHARED_KEY_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace hop::security {

/**
 * The TLS pre-shared key that the device and the configurator share.
 *
 * Each device ships with its own key as 64 hex digits, so only someone who holds it can
 * configure the device. The 32 bytes live inside the object and are wiped on destruction, so
 * each copy wipes its own.
 */
class PreSharedKey {
  public:
    static constexpr std::size_t LENGTH = 32;

    /** Decode exactly 64 hex digits in either case, or return nullopt for any other text. */
    [[nodiscard]]
    static std::optional<PreSharedKey> parse(std::string_view hex);

    /**
     * Read the key from the first line of a file.
     *
     * @param path File containing the key as 64 hex digits.
     * @param error Zero on success, -EINVAL if the line is not a key, or the negative errno of a
     *              failed open or read.
     * @return The key, or std::nullopt if error is set.
     */
    [[nodiscard]]
    static std::optional<PreSharedKey> read_file(const char* path, int& error);

    /** Wipe the key bytes. */
    ~PreSharedKey();

    PreSharedKey(const PreSharedKey&) noexcept            = default;
    PreSharedKey& operator=(const PreSharedKey&) noexcept = default;

    /** Borrow the key bytes without copying them. */
    [[nodiscard]]
    std::span<const std::uint8_t, LENGTH> bytes() const noexcept {
        return m_bytes;
    }

  private:
    /** Start from zero bytes. Only parse fills in a key, so every key comes from valid text. */
    PreSharedKey() noexcept = default;

    std::array<std::uint8_t, LENGTH> m_bytes{};
};

} // namespace hop::security

#endif // HOP_LIB_INCLUDE_HOP_SECURITY_PRE_SHARED_KEY_HPP
