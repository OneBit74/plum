// SPDX-License-Identifier: MPL-2.0
#include "plum/text/utf8.hpp"

#include <cstdint>

namespace plum {

std::u32string decodeUtf8(std::string_view text) {
  constexpr char32_t kReplacement = U'�';
  std::u32string out;
  out.reserve(text.size());

  std::size_t i = 0;
  while (i < text.size()) {
    const auto lead = static_cast<std::uint8_t>(text[i]);
    std::size_t length = 0;
    char32_t value = 0;
    char32_t minimum = 0;
    if (lead < 0x80U) {
      out.push_back(lead);
      ++i;
      continue;
    }
    if ((lead & 0xE0U) == 0xC0U) {
      length = 2;
      value = lead & 0x1FU;
      minimum = 0x80;
    } else if ((lead & 0xF0U) == 0xE0U) {
      length = 3;
      value = lead & 0x0FU;
      minimum = 0x800;
    } else if ((lead & 0xF8U) == 0xF0U) {
      length = 4;
      value = lead & 0x07U;
      minimum = 0x10000;
    } else {
      out.push_back(kReplacement);  // stray continuation byte or invalid lead
      ++i;
      continue;
    }

    std::size_t consumed = 1;
    for (; consumed < length && i + consumed < text.size(); ++consumed) {
      const auto next = static_cast<std::uint8_t>(text[i + consumed]);
      if ((next & 0xC0U) != 0x80U) {
        break;
      }
      value = (value << 6U) | (next & 0x3FU);
    }
    const bool valid = consumed == length && value >= minimum && value <= 0x10FFFF &&
                       (value < 0xD800 || value > 0xDFFF);
    out.push_back(valid ? value : kReplacement);
    i += consumed;
  }
  return out;
}

void appendUtf8(std::string& out, char32_t codepoint) {
  if ((codepoint >= 0xD800 && codepoint <= 0xDFFF) || codepoint > 0x10FFFF) {
    codepoint = U'\uFFFD';
  }
  auto byte = [&](std::uint32_t value) { out.push_back(static_cast<char>(value)); };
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

void popBackUtf8(std::string& text) {
  // Drop continuation bytes (10xxxxxx), then the lead byte.
  while (!text.empty() && (static_cast<std::uint8_t>(text.back()) & 0xC0U) == 0x80U) {
    text.pop_back();
  }
  if (!text.empty()) {
    text.pop_back();
  }
}

}  // namespace plum
