#ifndef HOP_LIB_INCLUDE_HOP_DETAIL_VALIDATION_HPP
#define HOP_LIB_INCLUDE_HOP_DETAIL_VALIDATION_HPP

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace hop::detail {

/** Return true if every byte is printable ASCII. Empty input also passes. */
[[nodiscard]]
constexpr bool is_printable_ascii(std::string_view value) noexcept {
    return std::ranges::all_of(value, [](char c) { return c >= ' ' && c <= '~'; });
}

/** Return true if the byte count matches and every byte belongs to the alphabet. */
[[nodiscard]]
constexpr bool matches_format(std::string_view value, std::size_t length,
                              std::string_view alphabet) noexcept {
    return value.size() == length && value.find_first_not_of(alphabet) == std::string_view::npos;
}

} // namespace hop::detail

#endif // HOP_LIB_INCLUDE_HOP_DETAIL_VALIDATION_HPP
