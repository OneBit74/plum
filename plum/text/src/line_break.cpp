// SPDX-License-Identifier: MPL-2.0
// Where a shaped line may be broken: the Unicode line breaking algorithm (UAX #14) by
// libunibreak, turned into pieces with their widths, once per shaped run.
#include <algorithm>
#include <string>

#include <graphemebreak.h>
#include <linebreak.h>

#include "plum/text/shaped_run.hpp"
#include "plum/text/utf8.hpp"
#include "plum/text/word_list.hpp"

namespace plum {
namespace {

constexpr char32_t kSoftHyphen = 0xAD;

// Spaces a line may break behind (not the no-break ones: U+00A0, U+2007, U+202F).
bool isBreakSpace(char32_t c) {
  return c == U' ' || c == U'\t' || c == 0x1680 || (c >= 0x2000 && c <= 0x200A && c != 0x2007) || c == 0x205F ||
         c == 0x3000;
}

// One code point per character start, also where the UTF-8 is malformed.
std::vector<utf32_t> codepointsAt(std::string_view text, const std::vector<std::uint32_t>& boundaries) {
  const std::u32string decoded = decodeUtf8(text);
  std::vector<utf32_t> codepoints(decoded.begin(), decoded.end());
  if (codepoints.size() + 1 != boundaries.size()) {
    codepoints.clear();
    for (std::size_t i = 0; i + 1 < boundaries.size(); ++i) {
      codepoints.push_back(decodeUtf8(text.substr(boundaries[i], boundaries[i + 1] - boundaries[i])).front());
    }
  }
  return codepoints;
}

}  // namespace

std::string_view withoutTrailingSpaces(std::string_view line) {
  while (!line.empty()) {
    std::size_t last = line.size() - 1;
    while (last > 0 && (static_cast<unsigned char>(line[last]) & 0xC0U) == 0x80U) {
      --last;
    }
    const bool space = last + 1 == line.size() ? isBreakSpace(static_cast<unsigned char>(line[last]))
                                               : isBreakSpace(decodeUtf8(line.substr(last)).front());
    if (!space) {
      break;
    }
    line = line.substr(0, last);
  }
  return line;
}

void ShapedRun::computePieces(std::string_view text, float hyphen, const WordLists& words) {
  pieces.clear();
  characterStarts.assign(boundaries.size(), true);
  widestPiece = 0.0F;
  const std::vector<utf32_t> codepoints = codepointsAt(text, boundaries);
  const std::size_t n = codepoints.size();
  if (n == 0) {
    return;
  }
  // What both report about a character is about the place behind it. "-strict" is Unicode's
  // default: no line starts with a small kana or a prolonged sound mark. The language is not known.
  std::vector<char> lineBreaks(n);
  set_linebreaks_utf32(codepoints.data(), n, "-strict", lineBreaks.data());
  // To these rules, text without spaces between words is one word; a dictionary knows better.
  if (!words.empty() && std::ranges::any_of(codepoints, [](utf32_t c) { return detail::hasNoSpaces(c); })) {
    for (const std::size_t start : detail::wordStartsWithin(std::u32string{codepoints.begin(), codepoints.end()}, words)) {
      lineBreaks[start - 1] = LINEBREAK_ALLOWBREAK;
    }
  }
  std::vector<char> graphemes(n);
  set_graphemebreaks_utf32(codepoints.data(), n, nullptr, graphemes.data());
  std::vector<bool> glyphStarts(n + 1, false);
  for (const ShapedGlyph& g : glyphs) {
    glyphStarts[static_cast<std::size_t>(std::ranges::lower_bound(boundaries, g.cluster) - boundaries.begin())] = true;
  }

  ShapedPiece piece;
  float trailing = 0.0F;    // the spaces at the piece's end so far
  bool wordStarts = true;   // only hyphens since the last space
  for (std::size_t i = 0; i < n; ++i) {
    const auto c = static_cast<char32_t>(codepoints[i]);
    piece.width += advances[i];
    trailing = isBreakSpace(c) ? trailing + advances[i] : 0.0F;
    piece.body = trailing > 0.0F ? piece.body : piece.width;
    wordStarts = isBreakSpace(c) || (wordStarts && c == U'-');
    characterStarts[i + 1] = graphemes[i] == GRAPHEMEBREAK_BREAK && !detail::stacksNext(c);
    const bool allowed = (lineBreaks[i] == LINEBREAK_ALLOWBREAK || lineBreaks[i] == LINEBREAK_MUSTBREAK) &&
                         glyphStarts[i + 1] &&          // not inside a ligature ("->")
                         !(wordStarts && c == U'-');    // "-5", "--flag" (rule LB20a of Unicode 16)
    if (i + 1 < n && !allowed) {
      continue;
    }
    piece.end = boundaries[i + 1];
    // At the text's end the hyphen is among the glyphs (SlugFont::shape).
    piece.hyphen = c == kSoftHyphen && i + 1 < n ? hyphen : 0.0F;
    widestPiece = std::max(widestPiece, piece.body + piece.hyphen);
    pieces.push_back(piece);
    piece = {};
    trailing = 0.0F;
  }
  characterStarts[n] = true;
}

}  // namespace plum
