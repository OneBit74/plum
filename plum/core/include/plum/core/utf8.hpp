// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <string>

namespace plum {

/// Appends `codepoint` as UTF-8. Surrogates and values past U+10FFFF become U+FFFD.
inline void appendUtf8(std::string& out, char32_t codepoint) {
  if ((codepoint >= 0xD800 && codepoint <= 0xDFFF) || codepoint > 0x10FFFF) {
    codepoint = U'\uFFFD';
  }
  const auto byte = [&out](char32_t value) { out += static_cast<char>(static_cast<unsigned char>(value)); };
  if (codepoint < 0x80) {
    byte(codepoint);
  } else if (codepoint < 0x800) {
    byte(0xC0U | (codepoint >> 6U));
    byte(0x80U | (codepoint & 0x3FU));
  } else if (codepoint < 0x10000) {
    byte(0xE0U | (codepoint >> 12U));
    byte(0x80U | ((codepoint >> 6U) & 0x3FU));
    byte(0x80U | (codepoint & 0x3FU));
  } else {
    byte(0xF0U | (codepoint >> 18U));
    byte(0x80U | ((codepoint >> 12U) & 0x3FU));
    byte(0x80U | ((codepoint >> 6U) & 0x3FU));
    byte(0x80U | (codepoint & 0x3FU));
  }
}

}  // namespace plum
