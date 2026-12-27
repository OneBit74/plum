// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

#include "plum/text/font_face.hpp"
#include "plum/text/shaped_run.hpp"

namespace plum {

/// Where a glyph's data lives in the band texture and how to find its bands. Matches the
/// per-glyph inputs of the Slug shaders (tex.zw and bnd in the reference vertex shader).
struct SlugGlyph {
  std::uint16_t bandLocX{};  // glyph data location in the band texture
  std::uint16_t bandLocY{};
  std::uint8_t bandMaxX{};   // vertical band count - 1 (bands split along x)
  std::uint8_t bandMaxY{};   // horizontal band count - 1 (bands split along y)
  glm::vec4 bandTransform{0.0F};  // band index = em coord * (x, y) + (z, w)
  glm::vec4 bounds{0.0F};         // em-space (min x, min y, max x, max y) of the control points
  float advance{};                // em
  bool empty{true};               // no outline (e.g. space): advance only, nothing to draw
};

/// Curve and band textures for a set of glyphs of one font, ready to upload:
///  - curve texture: RGBA16F, (x1, y1, x2, y2) control points in em space
///  - band texture: RG16UI, per-glyph band headers and curve-location lists
/// Both are kTextureWidth texels wide; rows grow as needed.
/// The renderer's: what is in it changes with the text shaders, without a compatibility promise.
struct SlugFontData {
  static constexpr std::uint32_t kTextureWidth = 4096;  // fixed by the Slug shaders

  FontMetrics metrics;
  std::vector<std::uint16_t> curveTexels;  // 4 half floats per texel
  std::vector<std::uint16_t> bandTexels;   // 2 uint16 per texel
  std::uint32_t curveRows{};
  std::uint32_t bandRows{};
  std::unordered_map<std::uint32_t, SlugGlyph> glyphs;      // by glyph index
  std::unordered_map<char32_t, std::uint32_t> glyphIndices;  // code point -> glyph index

  /// Glyph for a code point, or nullptr if it was not built.
  [[nodiscard]] const SlugGlyph* find(char32_t codepoint) const;
  /// Glyph by glyph index (as shaping returns them), or nullptr if it was not built.
  [[nodiscard]] const SlugGlyph* findGlyph(std::uint32_t glyphIndex) const;
};

/// Builds Slug data for the given code points, plus .notdef (glyph 0, found under code
/// point 0). Code points the font lacks map to .notdef.
/// Throws std::runtime_error if a glyph is too complex for one texture row.
[[nodiscard]] SlugFontData buildSlugFontData(const FontFace& face,
                                             std::span<const char32_t> codepoints);

/// Counters of SlugFont::shape()'s cache, for profiling (see shapeCacheStats()).
struct ShapeCacheStats {
  std::uint64_t hits{};
  std::uint64_t misses{};  // strings shaped with HarfBuzz
  std::size_t entries{};   // strings cached now
};

/// A font whose Slug data grows on demand: ensureGlyphs() builds glyphs for code points it
/// has not seen yet and appends them to the curve and band textures (existing texels never
/// move, so earlier glyph data stays valid). Code points the font lacks are recorded as
/// .notdef and not retried. version() changes whenever glyphs were added, which tells the
/// renderer to re-upload the textures. Not thread-safe.
class SlugFont {
 public:
  /// Builds .notdef plus `initial`.
  explicit SlugFont(FontFace face, std::u32string_view initial = {});
  ~SlugFont();
  SlugFont(const SlugFont&) = delete;
  SlugFont& operator=(const SlugFont&) = delete;

  /// References stay valid across ensureGlyphs() (glyphs are stored by node, textures only
  /// grow), but the texel vectors may reallocate.
  [[nodiscard]] const SlugFontData& data() const;
  [[nodiscard]] const FontMetrics& metrics() const { return data().metrics; }
  [[nodiscard]] std::uint64_t version() const;

  /// Adds glyphs for code points not built yet (control characters are skipped). Returns
  /// true if anything was added. Cheap when everything is known: one lookup per character.
  bool ensureGlyphs(std::u32string_view codepoints);
  bool ensureGlyphs(std::string_view utf8);

  /// Becomes the font `face`, with glyphs for every code point this one had: for a file that
  /// changed (IFontCache::reload()). The fallbacks and word lists stay. Textures are new, so the renderer
  /// must be given the font again, and fonts that have this one as a fallback shape anew after
  /// setFallbacks(). When a glyph cannot be built, throws and stays as it was.
  void reload(FontFace face);

  /// Shapes one line of UTF-8 text (no line breaks) with HarfBuzz and builds the glyphs it
  /// uses (which may be glyphs no code point maps to, such as ligatures). `features`:
  /// OpenType features, comma separated ("tnum", "-liga"); empty = the font's defaults.
  /// A soft hyphen (U+00AD) shows only as the last character: where a line was broken at it.
  /// Results are cached per string, features and order; the shared pointer stays valid however
  /// the cache changes.
  /// `fonts`: parts in other fonts (the last one over a character counts), which still belong
  /// to one line: direction and line breaks come from all of it. A character such a font lacks
  /// comes from this font and its fallbacks.
  /// `order`: the paragraph's direction and, for a line of a wrapped one, the order its
  /// characters have in it (TextLine::order()).
  [[nodiscard]] std::shared_ptr<const ShapedRun> shape(std::string_view utf8, std::string_view features = {},
                                                       std::span<const FontRange> fonts = {}, LineOrder order = {});
  /// Hits and misses of shape()'s cache since the font was made or the last reset.
  [[nodiscard]] ShapeCacheStats shapeCacheStats() const;
  void resetShapeCacheStats();

  /// Fonts for characters this one lacks, tried in order (a fallback chain). Shaping
  /// splits a line into runs by the first font that has each character (spaces stay with
  /// the run before them, combining marks with their base) and shapes each run with its
  /// font; ShapedGlyph::font says which. The fonts are kept alive; no cycles, please.
  void setFallbacks(std::vector<std::shared_ptr<SlugFont>> fallbacks);
  [[nodiscard]] const std::vector<std::shared_ptr<SlugFont>>& fallbacks() const;
  /// Font `index` of the chain: 0 = this font, n = fallbacks()[n - 1] (null if none).
  [[nodiscard]] SlugFont* chainFont(std::uint8_t index);
  /// The font of a ShapedGlyph::font from shape() with the same `fonts`: behind the chain come
  /// the ranges' (null if there is none).
  [[nodiscard]] SlugFont* glyphFont(std::uint8_t index, std::span<const FontRange> fonts);
  /// The words of languages that are written without spaces between them (WordList): lines break
  /// between those. What was shaped before is shaped again. IFontCache::loadWords() sets them for
  /// all of its fonts; the first font of a text counts, not its fallbacks.
  void setWordLists(WordLists lists);
  [[nodiscard]] const WordLists& wordLists() const;
  /// Whether this font itself has a glyph for the code point (not counting fallbacks).
  [[nodiscard]] bool hasGlyph(char32_t codepoint) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

/// Slug data for outlines that come from no font (filled paths): each add() builds one
/// glyph and appends it to the textures like SlugFont does, so earlier glyphs stay valid
/// until clear(). Coordinates go into half floats: keep them within about [-1, 1].
class SlugOutlineSet {
 public:
  SlugOutlineSet();
  ~SlugOutlineSet();
  SlugOutlineSet(const SlugOutlineSet&) = delete;
  SlugOutlineSet& operator=(const SlugOutlineSet&) = delete;

  /// Builds the outline's glyph. The reference stays valid until clear().
  /// Throws std::runtime_error if the outline has too many curves for one texture row.
  const SlugGlyph& add(const GlyphOutline& outline);
  /// Drops every glyph; the textures start empty again.
  void clear();
  [[nodiscard]] const SlugFontData& data() const;
  /// Changes whenever glyphs were added or cleared.
  [[nodiscard]] std::uint64_t version() const;
  /// Changes on clear() only: texels before the end may have changed.
  [[nodiscard]] std::uint64_t generation() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

/// Max bands per direction considered when choosing band counts for a glyph.
inline constexpr int kMaxSlugBands = 16;
/// Bands overlap by this much (em) so curves on a band edge land in both.
inline constexpr float kSlugBandEpsilon = 1.0F / 1024.0F;

}  // namespace plum
