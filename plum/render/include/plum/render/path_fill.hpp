// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <unordered_map>

#include <glm/glm.hpp>

#include "plum/render/path.hpp"
#include "plum/text/glyph_outline.hpp"
#include "plum/text/slug_font_data.hpp"
#include "plum/text/text_layout.hpp"

namespace plum {

/// A Path's inside as a Slug outline: every subpath a contour (open ones closed with a
/// line), mapped into [-1, 1] with y up for the half floats of Slug's curve texture:
/// outline point = ((p.x - center.x) * scale, (center.y - p.y) * scale).
struct FillOutline {
  GlyphOutline outline;
  glm::vec2 center{0.0F};
  float scale{0.0F};  // 0: nothing to fill
};

/// `tolerance`: how far (path units) the outline may deviate from the path's cubics.
[[nodiscard]] FillOutline fillOutline(const Path& path, float tolerance = 0.05F);

/// The fills drawn by a renderer: each distinct outline is built once into a
/// SlugOutlineSet and drawn as one glyph quad with the text shader (nonzero winding,
/// antialiased like text). Equal shapes share their glyph wherever they are drawn (the
/// outline is independent of position and size). Pure CPU; the renderer uploads data().
class PathFills {
 public:
  /// The quad that fills `path` drawn with `transform` (screen coordinates in path units:
  /// pass the transform with the quad), or nullopt when there is nothing to fill.
  /// The glyph it points to stays valid until the next beginFrame().
  [[nodiscard]] std::optional<GlyphQuad> quadFor(const Path& path, const glm::mat3& transform);
  /// Starts a frame. When most of the data belongs to fills not drawn in the last frame,
  /// it is rebuilt from the fills that were (their glyphs move: call before any draw).
  void beginFrame();

  [[nodiscard]] const SlugFontData& data() const { return set_.data(); }
  [[nodiscard]] std::uint64_t version() const { return set_.version(); }
  /// Changes when the data was rebuilt (upload everything again).
  [[nodiscard]] std::uint64_t generation() const { return set_.generation(); }
  [[nodiscard]] std::size_t size() const { return entries_.size(); }

 private:
  struct Entry {
    GlyphOutline outline;  // normalized; compared on a hash hit
    const SlugGlyph* glyph{};
    std::uint64_t lastUsed{};
    std::size_t curves{};
  };
  SlugOutlineSet set_;
  std::unordered_multimap<std::uint64_t, Entry> entries_;
  std::uint64_t frame_{0};
};

}  // namespace plum
