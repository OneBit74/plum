// SPDX-License-Identifier: MPL-2.0
#include "plum/text/shaped_run.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include "plum/text/utf8.hpp"

namespace plum {
namespace {

bool isContinuation(char c) { return (static_cast<unsigned char>(c) & 0xC0U) == 0x80U; }

bool isControlAt(std::string_view text, std::uint32_t start) {
  return static_cast<unsigned char>(text[start]) >= 0x80U && isBidiControl(decodeUtf8(text.substr(start, 4)).front());
}

}  // namespace

void ShapedRun::computeCarets(std::string_view text) {
  boundaries.clear();
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (!isContinuation(text[i])) {
      boundaries.push_back(static_cast<std::uint32_t>(i));
    }
  }
  boundaries.push_back(static_cast<std::uint32_t>(text.size()));

  // Each cluster's horizontal extent and direction, from the glyphs in visual order.
  struct Span {
    float left{};
    float right{};
    bool rtl{};
  };
  std::map<std::uint32_t, Span> clusters;
  float pen = 0.0F;
  for (const ShapedGlyph& g : glyphs) {
    auto [it, inserted] = clusters.try_emplace(g.cluster, Span{pen, pen + g.advance, g.rtl});
    if (!inserted) {
      it->second.left = std::min(it->second.left, pen);
      it->second.right = std::max(it->second.right, pen + g.advance);
    }
    pen += g.advance;
  }
  width = pen;

  // Characters share their cluster's width evenly, in reading order: from the left in
  // left-to-right clusters, from the right in right-to-left ones.
  const std::size_t n = boundaries.size();
  carets.assign(n, 0.0F);
  advances.assign(n, 0.0F);
  lefts.assign(n, 0.0F);
  std::vector<bool> rtlChar(n, false);
  for (std::size_t i = 0; i + 1 < n; ++i) {
    const std::uint32_t at = boundaries[i];
    auto it = clusters.upper_bound(at);
    if (it == clusters.begin()) {
      continue;  // not covered by any glyph (cannot happen with HarfBuzz output)
    }
    const auto next = it;
    --it;
    const std::uint32_t clusterEnd =
        next == clusters.end() ? static_cast<std::uint32_t>(text.size()) : next->first;
    const auto first = std::lower_bound(boundaries.begin(), boundaries.end(), it->first);
    const auto last = std::lower_bound(boundaries.begin(), boundaries.end(), clusterEnd);
    const auto place = std::lower_bound(first, last, at);
    std::ptrdiff_t count = std::max<std::ptrdiff_t>(last - first, 1);
    std::ptrdiff_t before = place - first;
    bool visible = true;
    if (count > 1) {
      // Invisible controls get nothing of it.
      const auto isControl = [text](std::uint32_t start) { return isControlAt(text, start); };
      if (const std::ptrdiff_t controls = std::count_if(first, last, isControl); controls > 0 && controls < count) {
        count -= controls;
        before -= std::count_if(first, place, isControl);
        visible = !isControl(at);
      }
    }
    const Span& span = it->second;
    const float each = (span.right - span.left) / static_cast<float>(count);
    const float share = visible ? each : 0.0F;
    const float passed = each * static_cast<float>(before);
    advances[i] = share;
    rtlChar[i] = span.rtl;
    lefts[i] = span.rtl ? span.right - passed - share : span.left + passed;
    carets[i] = span.rtl ? lefts[i] + share : lefts[i];
  }
  // The end caret: the trailing edge of the last character.
  if (n >= 2) {
    carets[n - 1] = rtlChar[n - 2] ? lefts[n - 2] : lefts[n - 2] + advances[n - 2];
    lefts[n - 1] = carets[n - 1];
  } else {
    carets[0] = 0.0F;
  }
}

float ShapedRun::caretAt(std::size_t byteOffset) const {
  if (boundaries.empty()) {
    return 0.0F;
  }
  const auto it = std::upper_bound(boundaries.begin(), boundaries.end(), byteOffset);
  if (it == boundaries.begin()) {
    return carets.front();
  }
  return carets[static_cast<std::size_t>(it - boundaries.begin()) - 1];
}

float ShapedRun::advanceAt(std::size_t byteOffset) const {
  const auto it = std::upper_bound(boundaries.begin(), boundaries.end(), byteOffset);
  if (it == boundaries.begin()) {
    return 0.0F;
  }
  return advances[static_cast<std::size_t>(it - boundaries.begin()) - 1];
}

std::size_t ShapedRun::offsetAt(float x) const {
  if (boundaries.empty()) {
    return 0;
  }
  // Carets are not monotonic across direction changes: take the nearest one (the first
  // of equals, so plain left-to-right text rounds as before).
  std::size_t best = 0;
  for (std::size_t i = 1; i < boundaries.size(); ++i) {
    if (std::abs(carets[i] - x) < std::abs(carets[best] - x)) {
      best = i;
    }
  }
  return boundaries[best];
}

std::vector<glm::vec2> ShapedRun::spans(std::size_t from, std::size_t to) const {
  std::vector<glm::vec2> parts;
  for (std::size_t i = 0; i + 1 < boundaries.size(); ++i) {
    if (boundaries[i] >= from && boundaries[i] < to && advances[i] > 0.0F) {
      parts.push_back({lefts[i], lefts[i] + advances[i]});
    }
  }
  std::sort(parts.begin(), parts.end(), [](glm::vec2 a, glm::vec2 b) { return a.x < b.x; });
  std::vector<glm::vec2> merged;
  for (const glm::vec2 piece : parts) {
    if (!merged.empty() && piece.x <= merged.back().y + 1e-4F) {
      merged.back().y = std::max(merged.back().y, piece.y);
    } else {
      merged.push_back(piece);
    }
  }
  return merged;
}

std::vector<FontRange> fontsWithin(std::span<const FontRange> fonts, std::size_t start, std::size_t end) {
  std::vector<FontRange> within;
  for (const FontRange& range : fonts) {
    const std::size_t from = std::max<std::size_t>(range.begin, start);
    const std::size_t to = std::min<std::size_t>(range.end, end);
    if (from < to && range.font != nullptr) {
      within.push_back({static_cast<std::uint32_t>(from - start), static_cast<std::uint32_t>(to - start), range.font});
    }
  }
  return within;
}

}  // namespace plum
