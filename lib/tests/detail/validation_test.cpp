#include "hop/detail/validation.hpp"
#include <gtest/gtest.h>
#include <string>

namespace {

using hop::detail::is_printable_utf8;
using namespace std::string_literals;

/** Accept every sequence length up to the last Unicode character. */
TEST(PrintableUtf8, AcceptsValidText) {
    EXPECT_TRUE(is_printable_utf8(""));
    EXPECT_TRUE(is_printable_utf8(" ~"));
    EXPECT_TRUE(is_printable_utf8("é"));
    EXPECT_TRUE(is_printable_utf8("カ"));
    EXPECT_TRUE(is_printable_utf8("🔑"));
    EXPECT_TRUE(is_printable_utf8("\xF4\x8F\xBF\xBF"));
}

/** Reject C0 controls, DEL and C1 controls, including the zero byte. */
TEST(PrintableUtf8, RejectsControlCharacters) {
    EXPECT_FALSE(is_printable_utf8("a\0b"s));
    EXPECT_FALSE(is_printable_utf8("a\nb"));
    EXPECT_FALSE(is_printable_utf8("a\x7F"));
    EXPECT_FALSE(is_printable_utf8("a\xC2\x85"));
}

/** Reject every malformed form that UTF-8 forbids. */
TEST(PrintableUtf8, RejectsMalformedSequences) {
    EXPECT_FALSE(is_printable_utf8("\x80"));             // stray continuation byte
    EXPECT_FALSE(is_printable_utf8("\xFF"));             // byte that never appears in UTF-8
    EXPECT_FALSE(is_printable_utf8("\xE3\x82"));         // truncated sequence
    EXPECT_FALSE(is_printable_utf8("\xE3\x82z"));        // missing continuation byte
    EXPECT_FALSE(is_printable_utf8("\xC0\xAF"));         // overlong slash
    EXPECT_FALSE(is_printable_utf8("\xE0\x80\xAF"));     // overlong slash
    EXPECT_FALSE(is_printable_utf8("\xED\xA0\x80"));     // UTF-16 surrogate
    EXPECT_FALSE(is_printable_utf8("\xF4\x90\x80\x80")); // past U+10FFFF
}

} // namespace
