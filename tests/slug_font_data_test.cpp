// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <algorithm>
#include <string>

#include "plum/text/slug_font_data.hpp"
#include "slug_reference.hpp"
#include "test_paths.hpp"

namespace {

using plum::FontFace;
using plum::SlugFontData;
using plum::SlugGlyph;

const std::filesystem::path kFonts = plum::testing_support::testAssets() / "fonts";

std::u32string printableAscii() {
  std::u32string text;
  for (char32_t c = 0x20; c < 0x7F; ++c) {
    text.push_back(c);
  }
  return text;
}

// Large enough that one pixel is far smaller than any glyph feature: edges become hard
// and coverage is effectively 0 or 1 away from the outline.
constexpr glm::vec2 kHardEdge{1.0e5F, 1.0e5F};

float coverage(const SlugFontData& font, char32_t c, glm::vec2 em) {
  const SlugGlyph* glyph = font.find(c);
  return plum::slug_reference::render(font, *glyph, em, kHardEdge);
}

class SlugFontDataTest : public ::testing::TestWithParam<const char*> {
 protected:
  void SetUp() override {
    const FontFace face{kFonts / GetParam()};
    const std::u32string text = printableAscii();
    font = plum::buildSlugFontData(face, text);
  }
  SlugFontData font;
};

TEST_P(SlugFontDataTest, BuildsEveryPrintableAsciiGlyph) {
  for (const char32_t c : printableAscii()) {
    const SlugGlyph* glyph = font.find(c);
    ASSERT_NE(glyph, nullptr) << static_cast<int>(c);
    EXPECT_GT(glyph->advance, 0.0F) << static_cast<int>(c);
    EXPECT_EQ(glyph->empty, c == U' ') << static_cast<int>(c);
  }
  EXPECT_EQ(font.curveTexels.size(), std::size_t{font.curveRows} * SlugFontData::kTextureWidth * 4);
  EXPECT_EQ(font.bandTexels.size(), std::size_t{font.bandRows} * SlugFontData::kTextureWidth * 2);
}

TEST_P(SlugFontDataTest, BandListsStayInOneRowAndAreSortedForEarlyExit) {
  for (const auto& [index, glyph] : font.glyphs) {
    if (glyph.empty) {
      continue;
    }
    const int horizontal = glyph.bandMaxY + 1;
    const int vertical = glyph.bandMaxX + 1;
    for (int band = 0; band < horizontal + vertical; ++band) {
      const glm::uvec2 header =
          plum::slug_reference::loadBand(font, {glyph.bandLocX + band, glyph.bandLocY});
      ASSERT_LE(glyph.bandLocX + header.y + header.x, SlugFontData::kTextureWidth);

      // Horizontal bands sort by max x, vertical ones by max y, both descending.
      const int axis = band < horizontal ? 0 : 1;
      float previous = std::numeric_limits<float>::max();
      for (std::uint32_t i = 0; i < header.x; ++i) {
        const glm::uvec2 loc = plum::slug_reference::loadBand(
            font, {glyph.bandLocX + header.y + i, glyph.bandLocY});
        ASSERT_LT(loc.x + 1, SlugFontData::kTextureWidth);
        const glm::vec4 p12 = plum::slug_reference::loadCurve(font, glm::ivec2(loc));
        const glm::vec4 p3 =
            plum::slug_reference::loadCurve(font, {static_cast<int>(loc.x) + 1, loc.y});
        const float maxCoord = std::max({p12[axis], p12[axis + 2], p3[axis]});
        EXPECT_LE(maxCoord, previous) << "glyph " << index << " band " << band;
        previous = maxCoord;
      }
    }
  }
}

TEST_P(SlugFontDataTest, RendersSolidStemAndEmptyCounter) {
  const SlugGlyph& i = *font.find(U'I');
  const glm::vec2 iCenter{(i.bounds.x + i.bounds.z) * 0.5F, (i.bounds.y + i.bounds.w) * 0.5F};
  EXPECT_FLOAT_EQ(coverage(font, U'I', iCenter), 1.0F);
  EXPECT_FLOAT_EQ(coverage(font, U'I', {i.bounds.x - 0.05F, iCenter.y}), 0.0F);

  // 'O': the middle is the counter (a hole), a point just inside the left edge is ink.
  const SlugGlyph& o = *font.find(U'O');
  const float midY = (o.bounds.y + o.bounds.w) * 0.5F;
  EXPECT_FLOAT_EQ(coverage(font, U'O', {(o.bounds.x + o.bounds.z) * 0.5F, midY}), 0.0F);
  EXPECT_FLOAT_EQ(coverage(font, U'O', {o.bounds.x + 0.02F, midY}), 1.0F);
}

TEST_P(SlugFontDataTest, EdgesAreAntialiasedAtSmallSizes) {
  // At 16 px per em a pixel centered on the stem's left edge is partially covered.
  const SlugGlyph& i = *font.find(U'I');
  const float midY = (i.bounds.y + i.bounds.w) * 0.5F;
  const float c = plum::slug_reference::render(font, i, {i.bounds.x, midY}, {16.0F, 16.0F});
  EXPECT_GT(c, 0.3F);
  EXPECT_LT(c, 0.7F);
}

INSTANTIATE_TEST_SUITE_P(Inter, SlugFontDataTest,
                         ::testing::Values("Inter-Regular.ttf", "Inter-Regular.otf"));

// The TrueType (quadratic) and CFF (cubic, converted) outlines of the same font should
// render the same shapes. Sample a grid over each glyph and allow a few disagreements
// for samples that land within the conversion tolerance of an edge.
TEST(SlugFontDataFormatsTest, TrueTypeAndCffRenderTheSameShapes) {
  const std::u32string text = U"aegsBOR8@&%?";
  const SlugFontData ttf =
      plum::buildSlugFontData(FontFace{kFonts / "Inter-Regular.ttf"}, text);
  const SlugFontData otf =
      plum::buildSlugFontData(FontFace{kFonts / "Inter-Regular.otf"}, text);

  constexpr int kGrid = 48;
  for (const char32_t c : text) {
    const glm::vec4 b = ttf.find(c)->bounds;
    int inked = 0;
    int mismatches = 0;
    for (int gy = 0; gy < kGrid; ++gy) {
      for (int gx = 0; gx < kGrid; ++gx) {
        const glm::vec2 p{b.x + ((b.z - b.x) * (static_cast<float>(gx) + 0.5F) / kGrid),
                          b.y + ((b.w - b.y) * (static_cast<float>(gy) + 0.5F) / kGrid)};
        const bool inTtf = coverage(ttf, c, p) > 0.5F;
        const bool inOtf = coverage(otf, c, p) > 0.5F;
        inked += inTtf ? 1 : 0;
        mismatches += inTtf != inOtf ? 1 : 0;
      }
    }
    EXPECT_GT(inked, kGrid * kGrid / 10) << "glyph " << static_cast<int>(c);
    EXPECT_LE(mismatches, kGrid * kGrid / 100) << "glyph " << static_cast<int>(c);
  }
}

}  // namespace

namespace {

TEST(SlugFontTest, AddsGlyphsOnDemandAndReportsChanges) {
  plum::SlugFont font{plum::FontFace{kFonts / "Inter-Regular.ttf"}, U"AB"};
  const std::uint64_t start = font.version();
  EXPECT_NE(font.data().find(U'A'), nullptr);
  EXPECT_EQ(font.data().find(U'C'), nullptr);

  EXPECT_TRUE(font.ensureGlyphs(std::u32string_view{U"CA"}));
  EXPECT_EQ(font.version(), start + 1);
  EXPECT_NE(font.data().find(U'C'), nullptr);
  EXPECT_FALSE(font.ensureGlyphs(std::string_view{"ABC\n"}));  // all known; '\n' skipped
  EXPECT_EQ(font.version(), start + 1);
}

TEST(SlugFontTest, MissingCodePointsMapToNotdefOnce) {
  plum::SlugFont font{plum::FontFace{kFonts / "Inter-Regular.ttf"}};
  EXPECT_TRUE(font.ensureGlyphs(std::u32string_view{U"\U0010FFFD"}));
  EXPECT_EQ(font.data().find(U'\U0010FFFD'), font.data().find(U'\0'));
  EXPECT_FALSE(font.ensureGlyphs(std::u32string_view{U"\U0010FFFD"}));  // not retried
}

TEST(SlugFontTest, LaterGlyphsRenderLikeABatchBuildAndEarlierDataStays) {
  plum::SlugFont grown{plum::FontFace{kFonts / "Inter-Regular.ttf"}, U"O"};
  const SlugGlyph before = *grown.data().find(U'O');
  const std::vector<std::uint16_t> bandsBefore = grown.data().bandTexels;
  grown.ensureGlyphs(std::u32string_view{U"g@&"});

  // New glyphs go after existing data (possibly into the unused rest of the last row), so
  // "O"'s band headers are where they were and unchanged.
  const SlugGlyph& after = *grown.data().find(U'O');
  EXPECT_EQ(after.bandLocX, before.bandLocX);
  EXPECT_EQ(after.bandLocY, before.bandLocY);
  const std::size_t headers = std::size_t{before.bandMaxX} + before.bandMaxY + 2;
  const std::size_t first = ((std::size_t{before.bandLocY} * SlugFontData::kTextureWidth) + before.bandLocX) * 2;
  EXPECT_TRUE(std::equal(bandsBefore.begin() + static_cast<std::ptrdiff_t>(first),
                         bandsBefore.begin() + static_cast<std::ptrdiff_t>(first + (headers * 2)),
                         grown.data().bandTexels.begin() + static_cast<std::ptrdiff_t>(first)));

  const SlugFontData batch = plum::buildSlugFontData(
      FontFace{kFonts / "Inter-Regular.ttf"}, std::u32string_view{U"Og@&"});
  constexpr int kGrid = 32;
  for (const char32_t c : std::u32string_view{U"Og@&"}) {
    const glm::vec4 b = batch.find(c)->bounds;
    int mismatches = 0;
    for (int gy = 0; gy < kGrid; ++gy) {
      for (int gx = 0; gx < kGrid; ++gx) {
        const glm::vec2 p{b.x + ((b.z - b.x) * (static_cast<float>(gx) + 0.5F) / kGrid),
                          b.y + ((b.w - b.y) * (static_cast<float>(gy) + 0.5F) / kGrid)};
        mismatches += (coverage(batch, c, p) > 0.5F) != (coverage(grown.data(), c, p) > 0.5F) ? 1 : 0;
      }
    }
    EXPECT_EQ(mismatches, 0) << static_cast<int>(c);
  }
}

}  // namespace
