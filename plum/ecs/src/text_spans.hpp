// SPDX-License-Identifier: MPL-2.0
// The fonts of a TextVisual's spans, for everything that measures or draws the text.
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/render/renderer.hpp"
#include "plum/text/shaped_run.hpp"
#include "plum/text/text_layout.hpp"

namespace plum::detail {

// The parts of `text` in other fonts, as the text functions take them. They stay valid while the
// spans keep their handles. Fonts the renderer does not have are left out; `missing` tells.
// `fontOf(handle)`: the font as a shared pointer, null if it is not there.
template <typename FontOf>
std::vector<FontRange> spanFonts(const TextVisual& text, const FontOf& fontOf, bool* missing = nullptr) {
  std::vector<FontRange> fonts;
  for (const TextSpan& span : text.spans) {
    if (!span.font || span.begin >= span.end) {
      continue;
    }
    if (const std::shared_ptr<SlugFont> font = fontOf(span.font)) {
      fonts.push_back({span.begin, span.end, font.get()});
    } else if (missing != nullptr) {
      *missing = true;
    }
  }
  return fonts;
}

inline std::vector<FontRange> spanFonts(const TextVisual& text, const IRenderer& renderer, bool* missing = nullptr) {
  return spanFonts(text, [&renderer](const FontHandle& handle) { return renderer.font(handle.id()); }, missing);
}

// What the size of a text depends on in its spans: only the fonts.
struct SpanFont {
  std::uint32_t begin{};
  std::uint32_t end{};
  FontId font{};
  friend bool operator==(const SpanFont&, const SpanFont&) = default;
};

inline bool sameSpanFonts(const std::vector<SpanFont>& kept, const std::vector<TextSpan>& spans) {
  std::size_t i = 0;
  for (const TextSpan& span : spans) {
    if (span.font && (i == kept.size() || kept[i++] != SpanFont{span.begin, span.end, span.font.id()})) {
      return false;
    }
  }
  return i == kept.size();
}

// Where the bytes [begin, end) of `entity`'s text are, in its own coordinates (x, y, width,
// height): one area per line they are on, more across changes of direction.
std::vector<glm::vec4> textAreas(flecs::entity entity, std::size_t begin, std::size_t end);

}  // namespace plum::detail
