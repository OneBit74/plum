// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <string>
#include <string_view>

namespace plum {

/// Decodes UTF-8. Malformed sequences (bad lead or continuation bytes, overlong forms,
/// surrogates, values past U+10FFFF, truncation) each become U+FFFD.
[[nodiscard]] std::u32string decodeUtf8(std::string_view text);

/// Appends `codepoint` as UTF-8. Surrogates and values past U+10FFFF become U+FFFD.
void appendUtf8(std::string& out, char32_t codepoint);

/// Removes the last code point (all of its bytes) from UTF-8 text; does nothing if empty.
void popBackUtf8(std::string& text);

/// Whether a character is one of Unicode's controls for the order of right-to-left text
/// (Bidi_Control: LRM, RLM, ALM and the embeddings, overrides and isolates). They are invisible.
[[nodiscard]] constexpr bool isBidiControl(char32_t c) {
  return c == 0x061C || c == 0x200E || c == 0x200F || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069);
}

}  // namespace plum
