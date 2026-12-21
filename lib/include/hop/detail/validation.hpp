#ifndef HOP_LIB_INCLUDE_HOP_DETAIL_VALIDATION_HPP
#define HOP_LIB_INCLUDE_HOP_DETAIL_VALIDATION_HPP

#include <cstddef>
#include <string_view>

namespace hop::detail {

/**
 * Return true for valid UTF-8 without control characters. Empty input passes.
 *
 * D-Bus strings must be valid UTF-8, so text that passes can always reach NetworkManager.
 */
[[nodiscard]]
constexpr bool is_printable_utf8(std::string_view value) noexcept {
    std::size_t offset = 0;
    while (offset < value.size()) {
        // The lead byte gives the sequence length and the top bits of the character.
        const auto lead     = static_cast<unsigned char>(value[offset]);
        std::size_t length  = 0;
        char32_t code_point = 0;
        char32_t shortest   = 0;
        if (lead < 0x80) {
            length     = 1;
            code_point = lead;
        } else if ((lead & 0xE0) == 0xC0) {
            length     = 2;
            code_point = lead & 0x1F;
            shortest   = 0x80;
        } else if ((lead & 0xF0) == 0xE0) {
            length     = 3;
            code_point = lead & 0x0F;
            shortest   = 0x800;
        } else if ((lead & 0xF8) == 0xF0) {
            length     = 4;
            code_point = lead & 0x07;
            shortest   = 0x10000;
        } else {
            return false;
        }

        if (value.size() - offset < length) {
            return false;
        }

        // Each continuation byte starts with the bits 10 and adds six bits to the character.
        for (std::size_t index = 1; index < length; ++index) {
            const auto byte = static_cast<unsigned char>(value[offset + index]);
            if ((byte & 0xC0) != 0x80) {
                return false;
            }

            code_point = (code_point << 6) | (byte & 0x3F);
        }

        // UTF-8 forbids longer encodings of shorter characters, UTF-16 surrogates and values
        // past Unicode.
        if (code_point < shortest || (code_point >= 0xD800 && code_point <= 0xDFFF) ||
            code_point > 0x10FFFF) {
            return false;
        }

        // Reject the C0 controls, DEL and the C1 controls.
        if (code_point < 0x20 || (code_point >= 0x7F && code_point <= 0x9F)) {
            return false;
        }

        offset += length;
    }

    return true;
}

/** Return true if the byte count matches and every byte belongs to the alphabet. */
[[nodiscard]]
constexpr bool matches_format(std::string_view value, std::size_t length,
                              std::string_view alphabet) noexcept {
    return value.size() == length && value.find_first_not_of(alphabet) == std::string_view::npos;
}

} // namespace hop::detail

#endif // HOP_LIB_INCLUDE_HOP_DETAIL_VALIDATION_HPP
