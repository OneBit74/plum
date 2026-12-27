// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include <glm/glm.hpp>

#include "plum/render/clip_rect.hpp"
#include "plum/text/shaped_run.hpp"

namespace plum {

/// A font registered with the renderer (see IRenderer::addFont).
enum class FontId : std::uint16_t {};

/// Another color for the bytes [begin, end) of a Text.
struct TextColorRange {
  std::uint32_t begin{};
  std::uint32_t end{};
  glm::vec4 color{1.0F};  // straight RGBA
};

/// Another font for the bytes [begin, end) of a Text.
struct TextFontRange {
  std::uint32_t begin{};
  std::uint32_t end{};
  FontId font{};
};

/// A run of text in window pixels (origin top-left, y down).
struct Text {
  FontId font{};
  std::string_view utf8;      // only read during IRenderer::drawText
  glm::vec2 position{0.0F};   // pen start on the first baseline
  float size{16.0F};          // pixels per em
  glm::vec4 color{1.0F};      // straight (not premultiplied) RGBA in [0, 1]
  std::uint8_t layer{0};
  float z{0.0F};
  /// Groups draws between layer and z: within a layer, everything with a lower stack draws
  /// before anything with a higher one, whatever their z (stacking contexts, see the ECS).
  std::uint16_t stack{0};
  /// Maps the laid-out text (pixels, from `position`) to the window; see affine2d.hpp.
  /// E.g. rotationAround(position, angle) spins the text around its pen start.
  glm::mat3 transform{1.0F};
  std::optional<ClipRect> clip{};  // window pixels drawn into; none draws everywhere
  /// A clip registered this frame (IRenderer::addClip): the draw is also cut to it and
  /// its parents (rounded, rotated, nested clips). kNoClipId: `clip` alone.
  ClipId clipId{kNoClipId};
  /// OpenType features in HarfBuzz syntax, comma separated: "tnum" (tabular digits),
  /// "-liga" (no ligatures), "ss01", "cv05=2"... Empty: the font's defaults.
  std::string_view features{};
  /// Parts in other colors than `color`; where they overlap the last one counts. They do not
  /// change the shaping: a ligature has the color of its first character. Only read during
  /// IRenderer::drawText.
  std::span<const TextColorRange> colors{};
  /// Parts in other fonts, the last one over a character counting; characters such a font lacks
  /// come from `font`. Only read during IRenderer::drawText.
  std::span<const TextFontRange> fonts{};
  /// The direction of the text's paragraphs. `levels`: for one line of a wrapped paragraph, the
  /// order its characters have in it (TextLine::levels with TextLine::direction, see
  /// wrapLines()). Only read during IRenderer::drawText.
  TextDirection direction{TextDirection::Auto};
  std::span<const std::uint8_t> levels{};
};

}  // namespace plum
