// SPDX-License-Identifier: MPL-2.0
#include "plum/text/slug_font_data.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include <glm/gtc/packing.hpp>

#include "plum/core/profiling.hpp"
#include "plum/text/utf8.hpp"
#include "bidi.hpp"
#include "shaper.hpp"

namespace plum {
namespace {

constexpr std::uint32_t kWidth = SlugFontData::kTextureWidth;

// Rounds to what the RGBA16F texture will hold, so all decisions below (band membership,
// sorting, straight-line tests) see exactly the values the shader sees.
glm::vec2 quantize(glm::vec2 p) {
  return {glm::unpackHalf1x16(glm::packHalf1x16(p.x)), glm::unpackHalf1x16(glm::packHalf1x16(p.y))};
}

struct TexelLoc {
  std::uint32_t x{};
  std::uint32_t y{};
};

// Hands out runs of texels that never cross a row: the shaders read x + 1 (curves) and
// x + i (band lists) without wrapping.
class RowAllocator {
 public:
  RowAllocator(std::vector<std::uint16_t>& texels, std::uint32_t channels, std::uint32_t& rows)
      : texels_(texels), channels_(channels), rows_(rows) {}

  TexelLoc allocate(std::uint32_t count) {
    if (count > kWidth) {
      throw std::runtime_error("glyph data does not fit in one texture row");
    }
    if (rows_ == 0 || cursor_ + count > kWidth) {
      texels_.resize(texels_.size() + (std::size_t{kWidth} * channels_), 0);
      ++rows_;
      cursor_ = 0;
    }
    const TexelLoc loc{cursor_, rows_ - 1};
    cursor_ += count;
    return loc;
  }

  std::uint16_t* texel(std::uint32_t x, std::uint32_t y) {
    return &texels_[((std::size_t{y} * kWidth) + x) * channels_];
  }

 private:
  std::vector<std::uint16_t>& texels_;
  std::uint32_t channels_;
  std::uint32_t& rows_;
  std::uint32_t cursor_{0};
};

struct PlacedCurve {
  QuadCurve curve;
  TexelLoc loc;
};

float minOf(float a, float b, float c) { return std::min({a, b, c}); }
float maxOf(float a, float b, float c) { return std::max({a, b, c}); }

// Axis 1 = horizontal bands (split along y, curves sorted by max x); axis 0 = vertical.
using Band = std::vector<const PlacedCurve*>;

std::vector<Band> assignBands(const std::vector<PlacedCurve>& curves, int axis, int bandCount,
                              float lo, float hi) {
  std::vector<Band> bands(static_cast<std::size_t>(bandCount));
  const float height = (hi - lo) / static_cast<float>(bandCount);
  const int other = 1 - axis;

  for (const PlacedCurve& placed : curves) {
    const QuadCurve& c = placed.curve;
    // A straight line along the band direction never crosses a ray parallel to it.
    if (c.p0[axis] == c.p1[axis] && c.p1[axis] == c.p2[axis]) {
      continue;
    }
    const float cMin = minOf(c.p0[axis], c.p1[axis], c.p2[axis]);
    const float cMax = maxOf(c.p0[axis], c.p1[axis], c.p2[axis]);
    for (int b = 0; b < bandCount; ++b) {
      const float bandLo = lo + (height * static_cast<float>(b)) - kSlugBandEpsilon;
      const float bandHi = lo + (height * static_cast<float>(b + 1)) + kSlugBandEpsilon;
      if (cMax >= bandLo && cMin <= bandHi) {
        bands[static_cast<std::size_t>(b)].push_back(&placed);
      }
    }
  }

  // Descending by the max coordinate along the ray, so the shader can stop early.
  for (Band& band : bands) {
    std::ranges::stable_sort(band, [other](const PlacedCurve* a, const PlacedCurve* b) {
      const QuadCurve& ca = a->curve;
      const QuadCurve& cb = b->curve;
      return maxOf(ca.p0[other], ca.p1[other], ca.p2[other]) >
             maxOf(cb.p0[other], cb.p1[other], cb.p2[other]);
    });
  }
  return bands;
}

// Fewest bands that reach the smallest possible "most curves in one band": that bounds
// the per-pixel loop length, which is what costs shader time.
std::vector<Band> chooseBands(const std::vector<PlacedCurve>& curves, int axis, float lo,
                              float hi) {
  std::vector<Band> best;
  std::size_t bestMax = std::numeric_limits<std::size_t>::max();
  for (int count = 1; count <= kMaxSlugBands; ++count) {
    std::vector<Band> bands = assignBands(curves, axis, count, lo, hi);
    std::size_t largest = 0;
    for (const Band& band : bands) {
      largest = std::max(largest, band.size());
    }
    if (largest < bestMax) {
      bestMax = largest;
      best = std::move(bands);
    }
  }
  return best;
}

class Builder {
 public:
  explicit Builder(SlugFontData& data)
      : curves_(data.curveTexels, 4, data.curveRows),
        bands_(data.bandTexels, 2, data.bandRows) {}

  SlugGlyph build(const GlyphOutline& outline) {
    SlugGlyph glyph{.advance = outline.advance};
    const std::vector<PlacedCurve> placed = placeCurves(outline);
    if (placed.empty()) {
      return glyph;
    }

    glm::vec2 lo{std::numeric_limits<float>::max()};
    glm::vec2 hi{std::numeric_limits<float>::lowest()};
    for (const PlacedCurve& p : placed) {
      for (const glm::vec2& point : {p.curve.p0, p.curve.p1, p.curve.p2}) {
        lo = glm::min(lo, point);
        hi = glm::max(hi, point);
      }
    }
    glyph.bounds = {lo.x, lo.y, hi.x, hi.y};
    glyph.empty = false;

    const std::vector<Band> horizontal = chooseBands(placed, 1, lo.y, hi.y);
    const std::vector<Band> vertical = chooseBands(placed, 0, lo.x, hi.x);
    glyph.bandMaxX = static_cast<std::uint8_t>(vertical.size() - 1);
    glyph.bandMaxY = static_cast<std::uint8_t>(horizontal.size() - 1);
    glyph.bandTransform = {bandScale(vertical.size(), lo.x, hi.x),
                           bandScale(horizontal.size(), lo.y, hi.y), 0.0F, 0.0F};
    glyph.bandTransform.z = -lo.x * glyph.bandTransform.x;
    glyph.bandTransform.w = -lo.y * glyph.bandTransform.y;

    writeBands(glyph, horizontal, vertical);
    return glyph;
  }

 private:
  static float bandScale(std::size_t count, float lo, float hi) {
    return hi > lo ? static_cast<float>(count) / (hi - lo) : 0.0F;
  }

  // Writes each contour as consecutive texels: texel k = (p0, p1) of curve k, and the
  // texel after the last curve holds its p2. Curve k's p2 is the next texel's p0.
  std::vector<PlacedCurve> placeCurves(const GlyphOutline& outline) {
    std::vector<PlacedCurve> placed;
    for (const std::vector<QuadCurve>& contour : outline.contours) {
      std::vector<QuadCurve> quantized;
      for (const QuadCurve& c : contour) {
        const QuadCurve q{quantize(c.p0), quantize(c.p1), quantize(c.p2)};
        if (q.p0 != q.p2 || q.p0 != q.p1) {
          quantized.push_back(q);
        }
      }
      if (quantized.empty()) {
        continue;
      }

      const auto count = static_cast<std::uint32_t>(quantized.size());
      const TexelLoc start = curves_.allocate(count + 1);
      for (std::uint32_t k = 0; k < count; ++k) {
        const QuadCurve& c = quantized[k];
        writeCurveTexel(start.x + k, start.y, c.p0, c.p1);
        placed.push_back({c, {start.x + k, start.y}});
      }
      writeCurveTexel(start.x + count, start.y, quantized.back().p2, glm::vec2{0.0F});
    }
    return placed;
  }

  void writeCurveTexel(std::uint32_t x, std::uint32_t y, glm::vec2 a, glm::vec2 b) {
    std::uint16_t* texel = curves_.texel(x, y);
    texel[0] = glm::packHalf1x16(a.x);
    texel[1] = glm::packHalf1x16(a.y);
    texel[2] = glm::packHalf1x16(b.x);
    texel[3] = glm::packHalf1x16(b.y);
  }

  // Layout per glyph, all in one row: horizontal band headers, vertical band headers,
  // then the curve-location lists. A header is (curve count, list offset from the glyph).
  // Adjacent bands with identical lists share one copy.
  void writeBands(SlugGlyph& glyph, const std::vector<Band>& horizontal,
                  const std::vector<Band>& vertical) {
    std::vector<const Band*> all;
    for (const Band& band : horizontal) {
      all.push_back(&band);
    }
    for (const Band& band : vertical) {
      all.push_back(&band);
    }

    std::vector<std::uint32_t> offsets(all.size());
    auto total = static_cast<std::uint32_t>(all.size());
    for (std::size_t i = 0; i < all.size(); ++i) {
      const bool sameAsPrevious = i > 0 && i != horizontal.size() && *all[i] == *all[i - 1];
      if (sameAsPrevious) {
        offsets[i] = offsets[i - 1];
      } else {
        offsets[i] = total;
        total += static_cast<std::uint32_t>(all[i]->size());
      }
    }

    const TexelLoc loc = bands_.allocate(total);
    glyph.bandLocX = static_cast<std::uint16_t>(loc.x);
    glyph.bandLocY = static_cast<std::uint16_t>(loc.y);
    for (std::size_t i = 0; i < all.size(); ++i) {
      std::uint16_t* header = bands_.texel(loc.x + static_cast<std::uint32_t>(i), loc.y);
      header[0] = static_cast<std::uint16_t>(all[i]->size());
      header[1] = static_cast<std::uint16_t>(offsets[i]);
      for (std::size_t j = 0; j < all[i]->size(); ++j) {
        std::uint16_t* entry =
            bands_.texel(loc.x + offsets[i] + static_cast<std::uint32_t>(j), loc.y);
        entry[0] = static_cast<std::uint16_t>((*all[i])[j]->loc.x);
        entry[1] = static_cast<std::uint16_t>((*all[i])[j]->loc.y);
      }
    }
  }

  RowAllocator curves_;
  RowAllocator bands_;
};

// A part of a text with one font and one direction.
struct Item {
  std::size_t start{};
  std::size_t end{};
  std::uint8_t font{};   // in the fallback chain: 0 the font itself
  std::uint8_t level{};  // bidi embedding level: odd = right to left
};

// The font of the chain for each character: the first that has it (`has(font, c)`; none has
// it: the first of all). Spaces join a run only between two characters of it (else they stay
// with the first font: a space between a right-to-left word and Latin text must not move to
// the RTL run's far end); so do bidi controls, which need no glyph. Combining marks stay with
// their base.
// `wanted`: per character the font of a range that covers it, which goes first (also for
// spaces, whose width differs in monospaced fonts); -1: none.
template <typename Has>
std::vector<int> chooseFonts(std::u32string_view codepoints, int fonts, const std::vector<int>& wanted, const Has& has) {
  constexpr int kNeutral = -1;
  std::vector<int> fontOf(codepoints.size(), 0);
  for (std::size_t i = 0; i < codepoints.size(); ++i) {
    const char32_t c = codepoints[i];
    if (!wanted.empty() && wanted[i] >= 0 && has(wanted[i], c)) {
      fontOf[i] = wanted[i];
    } else if (c == U' ' || isBidiControl(c)) {
      fontOf[i] = kNeutral;
    } else if (Shaper::isMark(c) && i > 0 && fontOf[i - 1] >= 0 && has(fontOf[i - 1], c)) {
      fontOf[i] = fontOf[i - 1];
    } else {
      for (int font = 0; font < fonts; ++font) {
        if (has(font, c)) {
          fontOf[i] = font;
          break;
        }
      }
    }
  }
  for (std::size_t i = 0; i < codepoints.size(); ++i) {
    if (fontOf[i] != kNeutral) {
      continue;
    }
    std::size_t next = i;
    while (next < codepoints.size() && fontOf[next] == kNeutral) {
      ++next;
    }
    const int before = i > 0 ? fontOf[i - 1] : 0;
    const int after = next < codepoints.size() ? fontOf[next] : 0;
    const int font = before == after ? before : 0;
    for (std::size_t j = i; j < next; ++j) {
      fontOf[j] = font;
    }
  }
  return fontOf;
}

std::size_t utf8Length(char32_t c) { return c < 0x80 ? 1 : c < 0x800 ? 2
                                                       : c < 0x10000 ? 3
                                                                     : 4; }

// Items of one font and one level each, in logical order; `end` and `start` in UTF-8 bytes.
std::vector<Item> splitItems(std::u32string_view codepoints, const std::vector<int>& fontOf,
                             const std::vector<std::uint8_t>& levels) {
  std::vector<Item> items;
  std::size_t byte = 0;
  for (std::size_t i = 0; i < codepoints.size(); ++i) {
    const char32_t c = codepoints[i];
    const std::size_t length = utf8Length(c);
    const auto font = static_cast<std::uint8_t>(fontOf[i]);
    if (!items.empty() && items.back().font == font && items.back().level == levels[i]) {
      items.back().end = byte + length;
    } else {
      items.push_back({byte, byte + length, font, levels[i]});
    }
    byte += length;
  }
  return items;
}

// Logical to visual order (bidi rule L2): from the highest level down to the lowest odd one,
// reverse every sequence of items at that level or higher (HarfBuzz orders the glyphs inside
// a right-to-left item itself).
void toVisualOrder(std::vector<Item>& items) {
  std::uint8_t highest = 0;
  std::uint8_t lowestOdd = 255;
  for (const Item& item : items) {
    highest = std::max(highest, item.level);
    if ((item.level & 1U) != 0) {
      lowestOdd = std::min(lowestOdd, item.level);
    }
  }
  for (int level = highest; level >= lowestOdd && level > 0; --level) {
    for (std::size_t i = 0; i < items.size();) {
      if (items[i].level < level) {
        ++i;
        continue;
      }
      std::size_t end = i;
      while (end < items.size() && items[end].level >= level) {
        ++end;
      }
      std::reverse(items.begin() + static_cast<std::ptrdiff_t>(i), items.begin() + static_cast<std::ptrdiff_t>(end));
      i = end;
    }
  }
}

}  // namespace

const SlugGlyph* SlugFontData::find(char32_t codepoint) const {
  const auto index = glyphIndices.find(codepoint);
  if (index == glyphIndices.end()) {
    return nullptr;
  }
  const auto glyph = glyphs.find(index->second);
  return glyph == glyphs.end() ? nullptr : &glyph->second;
}

const SlugGlyph* SlugFontData::findGlyph(std::uint32_t glyphIndex) const {
  const auto glyph = glyphs.find(glyphIndex);
  return glyph == glyphs.end() ? nullptr : &glyph->second;
}

namespace {

// Maps code points to glyphs, building glyphs not seen before. Returns true if any glyph
// (or code point mapping) was added.
bool addCodepoints(const FontFace& face, SlugFontData& data, Builder& builder,
                   std::u32string_view codepoints) {
  bool added = false;
  for (const char32_t codepoint : codepoints) {
    if (codepoint < 0x20 || data.glyphIndices.contains(codepoint)) {
      continue;
    }
    const std::uint32_t index = face.glyphIndex(codepoint);
    data.glyphIndices[codepoint] = index;
    if (!data.glyphs.contains(index)) {
      PLUM_ZONE_SCOPED_N("Build glyph");  // outline -> curve and band texels
      PLUM_ZONE_VALUE(codepoint);
      data.glyphs.emplace(index, builder.build(face.loadGlyph(index)));
    }
    added = true;
  }
  return added;
}

void addNotdef(const FontFace& face, SlugFontData& data, Builder& builder) {
  // .notdef (glyph 0) is always built, under code point 0, as the fallback for layout.
  data.glyphIndices[U'\0'] = 0;
  data.glyphs.emplace(0, builder.build(face.loadGlyph(0)));
}

}  // namespace

SlugFontData buildSlugFontData(const FontFace& face, std::span<const char32_t> codepoints) {
  SlugFontData data;
  data.metrics = face.metrics();
  Builder builder(data);
  addNotdef(face, data, builder);
  addCodepoints(face, data, builder, {codepoints.data(), codepoints.size()});
  return data;
}

struct SlugOutlineSet::Impl {
  Impl() : builder(std::in_place, data) {}
  SlugFontData data;
  std::optional<Builder> builder;  // references `data`; remade by clear()
  std::uint32_t next{0};           // glyph key of the next outline
  std::uint64_t version{1};
  std::uint64_t generation{1};
};

SlugOutlineSet::SlugOutlineSet() : impl_(std::make_unique<Impl>()) {}
SlugOutlineSet::~SlugOutlineSet() = default;

const SlugGlyph& SlugOutlineSet::add(const GlyphOutline& outline) {
  PLUM_ZONE_SCOPED_N("Build outline");
  const auto [it, inserted] = impl_->data.glyphs.emplace(impl_->next++, impl_->builder->build(outline));
  ++impl_->version;
  return it->second;
}

void SlugOutlineSet::clear() {
  impl_->builder.reset();
  impl_->data = SlugFontData{};
  impl_->builder.emplace(impl_->data);
  impl_->next = 0;
  ++impl_->version;
  ++impl_->generation;
}

const SlugFontData& SlugOutlineSet::data() const { return impl_->data; }
std::uint64_t SlugOutlineSet::version() const { return impl_->version; }
std::uint64_t SlugOutlineSet::generation() const { return impl_->generation; }

// The builder keeps its texture cursors and references `data`, so both live here, behind
// a pointer that never moves.
struct SlugFont::Impl {
  explicit Impl(FontFace f) : face(std::move(f)), builder(data), shaper(face.fileData()) {
    data.metrics = face.metrics();
  }

  // Bounded: cleared when it grows past this many strings (handed-out runs stay valid).
  static constexpr std::size_t kMaxCachedRuns = 4096;

  FontFace face;
  SlugFontData data;
  Builder builder;
  Shaper shaper;  // reads face's bytes, so declared after face (destroyed before it)
  std::unordered_map<std::string, std::shared_ptr<const ShapedRun>> runs;
  std::vector<std::shared_ptr<SlugFont>> fallbacks;
  WordLists words;
  // Names this font in the keys of other fonts' runs (FontRange): never used twice, and
  // another one after reload(). Fonts are used by one thread at a time, but not all by the same.
  std::uint64_t identity{nextIdentity.fetch_add(1, std::memory_order_relaxed)};
  static inline std::atomic<std::uint64_t> nextIdentity{1};
  std::uint64_t version{1};
  std::uint64_t shapeHits{};
  std::uint64_t shapeMisses{};

  // Builds glyph `index` if it is new; returns whether it was.
  bool buildGlyph(std::uint32_t index) {
    if (data.glyphs.contains(index)) {
      return false;
    }
    PLUM_ZONE_SCOPED_N("Build glyph");
    PLUM_ZONE_VALUE(index);
    data.glyphs.emplace(index, builder.build(face.loadGlyph(index)));
    ++version;
    return true;
  }
};

SlugFont::SlugFont(FontFace face, std::u32string_view initial)
    : impl_(std::make_unique<Impl>(std::move(face))) {
  addNotdef(impl_->face, impl_->data, impl_->builder);
  addCodepoints(impl_->face, impl_->data, impl_->builder, initial);
}

SlugFont::~SlugFont() = default;

const SlugFontData& SlugFont::data() const { return impl_->data; }
std::uint64_t SlugFont::version() const { return impl_->version; }

bool SlugFont::ensureGlyphs(std::u32string_view codepoints) {
  if (!addCodepoints(impl_->face, impl_->data, impl_->builder, codepoints)) {
    return false;
  }
  ++impl_->version;
  return true;
}

void SlugFont::reload(FontFace face) {
  PLUM_ZONE_SCOPED_N("Reload font");
  std::u32string known;
  for (const auto& [codepoint, index] : impl_->data.glyphIndices) {
    known.push_back(codepoint);
  }
  std::ranges::sort(known);
  auto fresh = std::make_unique<Impl>(std::move(face));
  addNotdef(fresh->face, fresh->data, fresh->builder);
  addCodepoints(fresh->face, fresh->data, fresh->builder, known);
  fresh->fallbacks = std::move(impl_->fallbacks);
  fresh->words = std::move(impl_->words);
  fresh->version = impl_->version + 1;
  impl_ = std::move(fresh);
}

ShapeCacheStats SlugFont::shapeCacheStats() const {
  return {.hits = impl_->shapeHits, .misses = impl_->shapeMisses, .entries = impl_->runs.size()};
}

void SlugFont::resetShapeCacheStats() {
  impl_->shapeHits = 0;
  impl_->shapeMisses = 0;
}

bool SlugFont::ensureGlyphs(std::string_view utf8) { return ensureGlyphs(decodeUtf8(utf8)); }

std::shared_ptr<const ShapedRun> SlugFont::shape(std::string_view utf8, std::string_view features,
                                                 std::span<const FontRange> ranges, LineOrder order) {
  Impl& impl = *impl_;
  // Key: the order and the ranges if any (each behind a byte no features start with), the
  // features, a separator that cannot occur in either, then the text.
  std::string key;
  const auto add = [&key](std::uint64_t value) { key.append(reinterpret_cast<const char*>(&value), sizeof(value)); };
  if (order.direction != TextDirection::Auto) {
    key += '\x02';
    key += static_cast<char>(order.direction);
    if (!order.levels.empty()) {
      const auto characters = static_cast<std::size_t>(
          std::ranges::count_if(utf8, [](char c) { return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U; }));
      order.levels = order.levels.first(std::min(characters, order.levels.size()));
    }
    add(order.levels.size());
    key.append(order.levels.begin(), order.levels.end());
  }
  if (!ranges.empty()) {
    key += '\x01';
    add(ranges.size());
    for (const FontRange& range : ranges) {
      add((std::uint64_t{range.begin} << 32U) | range.end);
      add(range.font != nullptr ? range.font->impl_->identity : 0);
    }
  }
  key += features;
  key += '\0';
  key += utf8;
  if (const auto it = impl.runs.find(key); it != impl.runs.end()) {
    ++impl.shapeHits;
    return it->second;
  }
  ++impl.shapeMisses;
  // Only misses get a zone: hits happen thousands of times per frame.
  PLUM_ZONE_SCOPED_N("Shape (cache miss)");
  PLUM_ZONE_TEXT(utf8.data(), utf8.size());

  // Soft hyphens are invisible (HarfBuzz hides them), except where a line ends with one.
  constexpr std::string_view kSoftHyphen = "\xC2\xAD";
  std::string hyphenated;
  std::string_view shown = utf8;
  float hyphen = 0.0F;
  if (utf8.ends_with(kSoftHyphen)) {
    hyphenated = std::string{utf8.substr(0, utf8.size() - kSoftHyphen.size())} + "-";
    shown = hyphenated;
  }
  if (utf8.contains(kSoftHyphen)) {
    hyphen = shape("-", features)->width;
  }

  const std::u32string codepoints = decodeUtf8(shown);
  const int fonts = 1 + static_cast<int>(std::min<std::size_t>(impl.fallbacks.size(), 254));
  std::vector<int> wanted;
  if (!ranges.empty()) {
    wanted.reserve(codepoints.size());
    std::size_t byte = 0;
    for (const char32_t c : codepoints) {
      const auto last = std::ranges::find_if(ranges.rbegin(), ranges.rend(), [byte](const FontRange& range) {
        return range.font != nullptr && byte >= range.begin && byte < range.end;
      });
      // By the font's first range: neighbouring ranges of one font are shaped together.
      int index = -1;
      if (last != ranges.rend()) {
        index = last->font == this
                    ? 0
                    : fonts + static_cast<int>(std::ranges::find(ranges, last->font, &FontRange::font) - ranges.begin());
      }
      wanted.push_back(index <= 255 ? index : -1);
      byte += utf8Length(c);
    }
  }
  const std::vector<int> fontOf = chooseFonts(codepoints, fonts, wanted, [&](int font, char32_t c) {
    return glyphFont(static_cast<std::uint8_t>(font), ranges)->hasGlyph(c);
  });
  // Bidi: direction runs (right-to-left words, numbers inside them...).
  bool rtlParagraph = order.direction == TextDirection::RightToLeft;
  std::vector<std::uint8_t> levels;
  if (order.direction != TextDirection::Auto && !codepoints.empty() && order.levels.size() == codepoints.size()) {
    levels.assign(order.levels.begin(), order.levels.end());
    resetTrailingSpaces(codepoints, rtlParagraph, levels);
  } else {
    levels = bidiLevels(codepoints, order.direction, rtlParagraph);
  }
  std::vector<Item> items = splitItems(codepoints, fontOf, levels);
  toVisualOrder(items);

  auto run = std::make_shared<ShapedRun>();
  if (items.empty()) {
    items.push_back({0, shown.size(), 0, 0});
  }
  for (const Item& item : items) {
    SlugFont& font = *glyphFont(item.font, ranges);
    font.impl_->shaper.shapeItem(shown, item.start, item.end - item.start, features, item.font,
                                 (item.level & 1U) != 0, run->glyphs);
  }
  for (const ShapedGlyph& g : run->glyphs) {
    glyphFont(g.font, ranges)->impl_->buildGlyph(g.glyph);
  }
  run->rtl = rtlParagraph;
  run->computeCarets(utf8);
  // One per character, also where the UTF-8 is malformed (there may be none then).
  if (levels.size() + 1 == run->boundaries.size() && std::ranges::any_of(levels, [](std::uint8_t level) { return level != 0; })) {
    run->levels = std::move(levels);
  }
  run->computePieces(utf8, hyphen, impl.words);
  if (impl.runs.size() >= Impl::kMaxCachedRuns) {
    PLUM_MESSAGE_L("text: shaped-run cache full, cleared");
    impl.runs.clear();
  }
  impl.runs.emplace(std::move(key), run);
  return run;
}

void SlugFont::setFallbacks(std::vector<std::shared_ptr<SlugFont>> fallbacks) {
  std::erase(fallbacks, nullptr);
  std::erase_if(fallbacks, [this](const auto& f) { return f.get() == this; });
  impl_->fallbacks = std::move(fallbacks);
  impl_->runs.clear();  // runs were shaped with the old chain
}

void SlugFont::setWordLists(WordLists lists) {
  impl_->words = std::move(lists);
  impl_->runs.clear();  // they break at other places now
}

const WordLists& SlugFont::wordLists() const { return impl_->words; }

const std::vector<std::shared_ptr<SlugFont>>& SlugFont::fallbacks() const { return impl_->fallbacks; }

SlugFont* SlugFont::chainFont(std::uint8_t index) {
  if (index == 0) {
    return this;
  }
  return index <= impl_->fallbacks.size() ? impl_->fallbacks[index - 1].get() : nullptr;
}

SlugFont* SlugFont::glyphFont(std::uint8_t index, std::span<const FontRange> fonts) {
  const std::size_t chain = 1 + std::min<std::size_t>(impl_->fallbacks.size(), 254);
  if (index < chain) {
    return chainFont(index);
  }
  return index - chain < fonts.size() ? fonts[index - chain].font : nullptr;
}

bool SlugFont::hasGlyph(char32_t codepoint) const { return impl_->face.glyphIndex(codepoint) != 0; }

}  // namespace plum
