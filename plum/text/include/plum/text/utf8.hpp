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

}  // namespace plum
