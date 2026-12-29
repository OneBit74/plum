// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <tuple>

#include "plum/text/text_editor.hpp"
#include "plum/text/text_layout.hpp"
#include "plum/text/utf8.hpp"
#include "test_paths.hpp"

namespace {

const std::filesystem::path kFonts = plum::testing_support::testAssets() / "fonts";

TEST(Utf8Test, DecodesOneToFourByteSequences) {
  EXPECT_EQ(plum::decodeUtf8("A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80"), U"Aé€\U0001F600");
}

TEST(Utf8Test, ReplacesMalformedInput) {
  EXPECT_EQ(plum::decodeUtf8("\x80"), U"�");                // stray continuation
  EXPECT_EQ(plum::decodeUtf8("\xC0\xAF"), U"�");            // overlong
  EXPECT_EQ(plum::decodeUtf8("\xED\xA0\x80"), U"�");        // surrogate
  EXPECT_EQ(plum::decodeUtf8("\xE2\x82"), U"�");            // truncated
  EXPECT_EQ(plum::decodeUtf8("\xE2\x82" "A"), U"�A");       // cut short, A survives
  EXPECT_EQ(plum::decodeUtf8("\xF4\x90\x80\x80"), U"�");    // past U+10FFFF
}

TEST(Utf8Test, EncodesAndRoundTrips) {
  std::string text;
  for (const char32_t c : U"A\u00E9\u20AC\U0001F600") {
    if (c != 0) {
      plum::appendUtf8(text, c);
    }
  }
  EXPECT_EQ(text, "A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");
  EXPECT_EQ(plum::decodeUtf8(text), U"A\u00E9\u20AC\U0001F600");

  std::string bad;
  plum::appendUtf8(bad, 0xD800);
  EXPECT_EQ(plum::decodeUtf8(bad), U"\uFFFD");
}

TEST(Utf8Test, PopBackRemovesWholeCodePoints) {
  std::string text = "a\xC3\xA9\xF0\x9F\x98\x80";
  plum::popBackUtf8(text);
  EXPECT_EQ(text, "a\xC3\xA9");
  plum::popBackUtf8(text);
  EXPECT_EQ(text, "a");
  plum::popBackUtf8(text);
  plum::popBackUtf8(text);  // empty: no-op
  EXPECT_EQ(text, "");
}

class TextLayoutTest : public ::testing::Test {
 protected:
  void SetUp() override {
    font = std::make_unique<plum::SlugFont>(plum::FontFace{kFonts / "Inter-Regular.ttf"},
                                              std::u32string_view{U"Hi Ab"});
  }
  // Pen advance of `text` as shaped (kerning included), in pixels.
  float shapedWidth(std::string_view text, float size) { return font->shape(text)->width * size; }
  std::unique_ptr<plum::SlugFont> font;
};

TEST_F(TextLayoutTest, AdvancesThePenAndSkipsEmptyGlyphs) {
  constexpr float kSize = 20.0F;
  const auto quads = plum::layoutText(*font, "Hi H", {100.0F, 50.0F}, kSize);
  ASSERT_EQ(quads.size(), 3U);  // the space advances but draws nothing
  // The third glyph starts where the shaped "Hi " ends (its own bounds offset aside).
  EXPECT_NEAR(quads[2].screenMin.x - quads[0].screenMin.x, shapedWidth("Hi ", kSize), 1e-3F);
}

TEST_F(TextLayoutTest, GlyphsKnowTheirPlaceInTheText) {
  const auto quads = plum::layoutText(*font, "Hi\nAb", {0.0F, 0.0F}, 20.0F);
  ASSERT_EQ(quads.size(), 4U);
  EXPECT_EQ(quads[1].cluster, 1U);
  EXPECT_EQ(quads[2].cluster, 3U);  // counted from the text's start, not the line's
  EXPECT_EQ(quads[3].cluster, 4U);
}

TEST_F(TextLayoutTest, MapsEmSpaceToPixelsWithDilation) {
  constexpr float kSize = 32.0F;
  const glm::vec2 origin{10.0F, 100.0F};
  const auto quads = plum::layoutText(*font, "H", origin, kSize);
  ASSERT_EQ(quads.size(), 1U);
  const plum::GlyphQuad& q = quads[0];

  // Corners satisfy screen = origin + em * size, with y flipped.
  EXPECT_FLOAT_EQ(q.screenMin.x, origin.x + (q.emMin.x * kSize));
  EXPECT_FLOAT_EQ(q.screenMax.x, origin.x + (q.emMax.x * kSize));
  EXPECT_FLOAT_EQ(q.screenMin.y, origin.y - (q.emMax.y * kSize));
  EXPECT_FLOAT_EQ(q.screenMax.y, origin.y - (q.emMin.y * kSize));
  // The quad is the glyph bounds grown by kGlyphDilationPixels on every side.
  const glm::vec4& b = q.glyph->bounds;
  EXPECT_NEAR((b.x - q.emMin.x) * kSize, plum::kGlyphDilationPixels, 1e-4F);
  EXPECT_NEAR((q.emMax.y - b.w) * kSize, plum::kGlyphDilationPixels, 1e-4F);
}

TEST_F(TextLayoutTest, DilationGrowsWhenTheTextWillBeShrunk) {
  constexpr float kSize = 32.0F;
  const auto normal = plum::layoutText(*font, "H", {0.0F, 0.0F}, kSize);
  const auto shrunk = plum::layoutText(*font, "H", {0.0F, 0.0F}, kSize, /*minScale=*/0.25F);
  const glm::vec4& b = normal[0].glyph->bounds;
  // Drawn at a quarter size, 4 layout pixels are needed for 1 pixel on screen.
  EXPECT_NEAR((b.x - shrunk[0].emMin.x) * kSize * 0.25F, plum::kGlyphDilationPixels, 1e-4F);
  EXPECT_LT(shrunk[0].emMin.x, normal[0].emMin.x);
}

TEST_F(TextLayoutTest, NewlineReturnsToOriginOneLineLower) {
  constexpr float kSize = 10.0F;
  const auto quads = plum::layoutText(*font, "H\nH", {5.0F, 20.0F}, kSize);
  ASSERT_EQ(quads.size(), 2U);
  const plum::FontMetrics& m = font->metrics();
  EXPECT_FLOAT_EQ(quads[1].screenMin.x, quads[0].screenMin.x);
  EXPECT_NEAR(quads[1].screenMin.y - quads[0].screenMin.y,
              (m.ascender - m.descender + m.lineGap) * kSize, 1e-4F);
}

TEST_F(TextLayoutTest, MeasuresWhatLayoutPlaces) {
  constexpr float kSize = 20.0F;
  const plum::TextMetrics m = plum::measureText(*font, "Hi H", kSize);
  EXPECT_FLOAT_EQ(m.width, shapedWidth("Hi H", kSize));
  EXPECT_FLOAT_EQ(m.ascent, font->metrics().ascender * kSize);
  EXPECT_FLOAT_EQ(m.height, m.lineHeight);

  const plum::TextMetrics two = plum::measureText(*font, "Hi\nH", kSize);
  EXPECT_FLOAT_EQ(two.height, 2.0F * two.lineHeight);
  EXPECT_FLOAT_EQ(two.width, shapedWidth("Hi", kSize));
}

TEST_F(TextLayoutTest, CharactersTheFontLacksShowNotdef) {
  const auto quads = plum::layoutText(*font, "\xF4\x8F\xBF\xBD", {0.0F, 0.0F}, 16.0F);  // U+10FFFD
  ASSERT_EQ(quads.size(), 1U);
  EXPECT_EQ(quads[0].glyph, font->data().findGlyph(0));
}

// --- Small text on the pixel rows ---

// Distance to the closest whole number.
float offGrid(float v) { return std::abs(v - std::round(v)); }

// Physical window rows of a glyph's outline (top, bottom) laid out at `y` in a window that
// starts `originY` further down.
glm::vec2 glyphRows(plum::SlugFont& font, std::string_view letter, float y, float size, float scale, float originY = 0.0F) {
  const plum::VerticalFit fit = plum::fitVertically(font.metrics(), size, scale, originY);
  const auto quads = plum::layoutText(font, letter, {3.3F, y}, size, scale, {}, fit);
  const plum::GlyphQuad& q = quads.at(0);
  const float perEm = (q.screenMax.y - q.screenMin.y) / (q.emMax.y - q.emMin.y);
  const float baseline = q.screenMax.y + (q.emMin.y * perEm);
  return {(baseline - (q.glyph->bounds.w * perEm) + originY) * scale, (baseline - (q.glyph->bounds.y * perEm) + originY) * scale};
}

TEST_F(TextLayoutTest, SmallTextFillsWholePixelRows) {
  for (const float scale : {1.0F, 1.25F, 1.5F, 2.0F}) {
    for (float physical = 10.0F; physical <= plum::kFitFullSize; physical += 1.0F) {
      SCOPED_TRACE(testing::Message() << physical << " physical px at " << scale << "x");
      const glm::vec2 rows = glyphRows(*font, "x", 50.37F, physical / scale, scale, 7.21F);
      EXPECT_LT(offGrid(rows.x), 5e-3F) << rows.x;  // the top of x
      EXPECT_LT(offGrid(rows.y), 1e-3F) << rows.y;  // the baseline
      EXPECT_LE(std::abs(rows.y - ((50.37F + 7.21F) * scale)), 0.52F);
    }
  }
}

TEST_F(TextLayoutTest, FittingKeepsWidthsAndStaysInTheLinesBox) {
  const std::string_view text = "Hbdf gypq j";
  const plum::FontMetrics& m = font->metrics();
  for (float size = 8.0F; size < 30.0F; size += 0.5F) {
    SCOPED_TRACE(size);
    const auto exact = plum::layoutText(*font, text, {3.3F, 40.0F}, size);
    const auto fitted = plum::layoutText(*font, text, {3.3F, 40.0F}, size, 1.0F, {}, plum::fitVertically(m, size, 1.0F, 0.0F));
    ASSERT_EQ(exact.size(), fitted.size());
    for (std::size_t i = 0; i < exact.size(); ++i) {
      EXPECT_EQ(exact[i].screenMin.x, fitted[i].screenMin.x);
      EXPECT_EQ(exact[i].screenMax.x, fitted[i].screenMax.x);
      // Selections and carets span ascender to descender: glyphs reach past them by less
      // than a pixel (the quads are a pixel larger).
      EXPECT_GT(fitted[i].screenMin.y + plum::kGlyphDilationPixels, 40.0F - (m.ascender * size) - 1.0F);
      EXPECT_LT(fitted[i].screenMax.y - plum::kGlyphDilationPixels, 40.0F - (m.descender * size) + 1.0F);
    }
  }
}

TEST_F(TextLayoutTest, HeightsGrowEvenlyWithTheSize) {
  float last = 0.0F;
  for (float size = 9.0F; size <= 32.0F; size += 1.0F) {
    SCOPED_TRACE(size);
    const float stretch = plum::fitVertically(font->metrics(), size, 1.0F, 0.0F).stretch;
    EXPECT_LE(std::abs(stretch - 1.0F), plum::kMaxFitStretch + 1e-6F);
    const float capHeight = font->metrics().capHeight * size * stretch;
    if (last > 0.0F) {
      EXPECT_GE(capHeight, last - 0.05F);
      EXPECT_LE(capHeight, last + 1.5F);
    }
    last = capHeight;
  }
}

TEST_F(TextLayoutTest, LargeTextAndFontsWithoutAnXHeightStayExact) {
  const auto isExact = [](const plum::VerticalFit& fit) { return fit.stretch == 1.0F && fit.pixelsPerUnit == 0.0F; };
  EXPECT_TRUE(isExact(plum::fitVertically(font->metrics(), plum::kFitEndSize, 1.0F, 0.0F)));
  EXPECT_TRUE(isExact(plum::fitVertically(font->metrics(), 14.0F, 2.0F, 0.0F)));
  plum::FontMetrics without = font->metrics();
  without.xHeight = 0.0F;
  EXPECT_TRUE(isExact(plum::fitVertically(without, 12.0F, 1.0F, 0.0F)));
  // Close to the end the stretch has almost faded out.
  EXPECT_NEAR(plum::fitVertically(font->metrics(), plum::kFitEndSize - 0.1F, 1.0F, 0.0F).stretch, 1.0F, 1e-3F);
}

TEST_F(TextLayoutTest, SmallTextMovesByWholePixels) {
  float last = glyphRows(*font, "x", 20.0F, 12.0F, 1.0F).y;
  int steps = 0;
  for (int i = 1; i <= 40; ++i) {
    const float now = glyphRows(*font, "x", 20.0F, 12.0F, 1.0F, 0.1F * static_cast<float>(i)).y;
    EXPECT_TRUE(std::abs(now - last) < 1e-3F || std::abs(now - last - 1.0F) < 1e-3F) << now - last;
    steps += now - last > 0.5F ? 1 : 0;
    last = now;
  }
  EXPECT_EQ(steps, 4);
  // Each line of a block stands on its own pixel edge.
  const auto lines = plum::layoutText(*font, "H\nH\nH", {0.0F, 20.4F}, 12.0F, 1.0F, {},
                                      plum::fitVertically(font->metrics(), 12.0F, 1.0F, 0.0F));
  ASSERT_EQ(lines.size(), 3U);
  EXPECT_LT(offGrid(lines[1].screenMin.y - lines[0].screenMin.y), 1e-3F);
  EXPECT_LT(offGrid(lines[2].screenMin.y - lines[1].screenMin.y), 1e-3F);
}

TEST(StemDarkeningTest, FadesOutAboveSmallSizesWithoutSteps) {
  EXPECT_EQ(plum::stemDarkening(11.0F), plum::kMaxDarkening);
  EXPECT_EQ(plum::stemDarkening(13.0F), plum::kMaxDarkening);
  EXPECT_EQ(plum::stemDarkening(plum::kDarkeningEndSize), 0.0F);
  EXPECT_EQ(plum::stemDarkening(22.0F), 0.0F);  // 11 px at 2x
  for (float size = 8.0F; size < 24.0F; size += 0.1F) {
    const float step = plum::stemDarkening(size) - plum::stemDarkening(size + 0.1F);
    EXPECT_GE(step, 0.0F);
    EXPECT_LE(step, 0.01F);
  }
}

// Where light is blended, dark text gains weight and light text loses some; with stem darkening
// it stays an amount that leaves coverage within 0 and 1.
TEST(LinearBlendingWeightTest, GoesByTheTextsLightness) {
  EXPECT_NEAR(plum::linearBlendingWeight({0, 0, 0, 1}), plum::kLinearWeightDark, 1e-6F);
  EXPECT_NEAR(plum::linearBlendingWeight({1, 1, 1, 0.5F}), plum::kLinearWeightLight, 1e-6F);
  EXPECT_GT(plum::linearBlendingWeight({0, 0, 1, 1}), plum::linearBlendingWeight({0, 1, 0, 1}));
  EXPECT_LE(plum::kLinearWeightDark + plum::kMaxDarkening, 1.0F);
}

// --- Shaping (HarfBuzz) ---

TEST_F(TextLayoutTest, KerningPullsPairsTogether) {
  // Inter kerns "AV" (and "To"): the pair is narrower than its letters' plain advances.
  const plum::FontFace face{kFonts / "Inter-Regular.ttf"};
  for (const auto& [pair, a, b] : {std::tuple{"AV", U'A', U'V'}, std::tuple{"To", U'T', U'o'}}) {
    const float plain = face.loadGlyph(face.glyphIndex(a)).advance + face.loadGlyph(face.glyphIndex(b)).advance;
    EXPECT_LT(font->shape(pair)->width, plain - 0.01F) << pair;
  }
}

TEST_F(TextLayoutTest, BuildsTheGlyphsShapingPicks) {
  const std::uint64_t before = font->version();
  const auto run = font->shape("Zebra");
  EXPECT_GT(font->version(), before);
  for (const plum::ShapedGlyph& g : run->glyphs) {
    EXPECT_NE(font->data().findGlyph(g.glyph), nullptr);
  }
  EXPECT_EQ(font->shape("Zebra"), run);  // cached
}

TEST_F(TextLayoutTest, CountsShapeCacheHitsAndMisses) {
  font->resetShapeCacheStats();
  (void)font->shape("cache me");
  (void)font->shape("cache me");
  (void)font->shape("cache me", "tnum");  // other features: another entry
  const plum::ShapeCacheStats stats = font->shapeCacheStats();
  EXPECT_EQ(stats.hits, 1U);
  EXPECT_EQ(stats.misses, 2U);
  EXPECT_GE(stats.entries, 2U);
  font->resetShapeCacheStats();
  EXPECT_EQ(font->shapeCacheStats().hits, 0U);
  EXPECT_EQ(font->shapeCacheStats().entries, stats.entries);  // only the counters reset
}

TEST_F(TextLayoutTest, CombiningMarksFormOneClusterWithCaretsSpreadOverIt) {
  // "e" + combining acute (U+0301): shaped into one glyph (the font's "é") or a base and a
  // positioned mark, either way a single cluster for both characters.
  const std::string text = "e\xCC\x81x";
  const auto run = font->shape(text);
  ASSERT_GE(run->glyphs.size(), 2U);
  EXPECT_EQ(run->glyphs[0].cluster, 0U);
  EXPECT_EQ(run->glyphs.back().cluster, 3U);  // "x"
  EXPECT_EQ(run->boundaries, (std::vector<std::uint32_t>{0, 1, 3, 4}));
  const float xStart = run->caretAt(3);
  EXPECT_NEAR(run->caretAt(1), xStart * 0.5F, 1e-5F);  // halfway through the e-acute cluster
  EXPECT_EQ(run->offsetAt(xStart * 0.6F), 1U);
  EXPECT_EQ(run->offsetAt(run->width + 1.0F), 4U);
}

TEST_F(TextLayoutTest, LigaturesAreOneGlyphWithCaretsInside) {
  // Inter's contextual alternates turn "->" into one arrow glyph.
  const auto run = font->shape("a->b");
  ASSERT_EQ(run->glyphs.size(), 3U);
  EXPECT_EQ(run->glyphs[1].cluster, 1U);
  EXPECT_EQ(run->glyphs[2].cluster, 3U);
  const float arrowStart = run->caretAt(1);
  const float arrowEnd = run->caretAt(3);
  EXPECT_NEAR(run->caretAt(2), (arrowStart + arrowEnd) * 0.5F, 1e-5F);  // between - and >
  // The arrow is a different glyph than "-" followed by ">".
  EXPECT_NE(run->glyphs[1].glyph, font->shape("-")->glyphs[0].glyph);
}

TEST_F(TextLayoutTest, OpenTypeFeaturesChangeTheShaping) {
  // "-calt" turns off Inter's contextual alternates: "->" stays two glyphs.
  EXPECT_EQ(font->shape("a->b")->glyphs.size(), 3U);
  EXPECT_EQ(font->shape("a->b", "-calt")->glyphs.size(), 4U);
  // "tnum": tabular digits, all as wide as each other ("1" is narrow by default).
  const float one = font->shape("1")->width;
  const float eight = font->shape("8")->width;
  EXPECT_LT(one, eight);
  EXPECT_FLOAT_EQ(font->shape("1", "tnum")->width, font->shape("8", "tnum")->width);
  // Several features, spaces allowed; garbage is ignored.
  EXPECT_EQ(font->shape("a->b", " tnum , -calt,%%")->glyphs.size(), 4U);
  // Measuring and layout take the same features.
  EXPECT_FLOAT_EQ(plum::measureText(*font, "1111", 10.0F, "tnum").width,
                  font->shape("1111", "tnum")->width * 10.0F);
}

// --- Font fallback ---

class FallbackTest : public TextLayoutTest {
 protected:
  void SetUp() override {
    TextLayoutTest::SetUp();
    hebrew = std::make_shared<plum::SlugFont>(plum::FontFace{kFonts / "NotoSansHebrew-Regular.ttf"});
    arabic = std::make_shared<plum::SlugFont>(plum::FontFace{kFonts / "NotoSansArabic-Regular.ttf"});
    font->setFallbacks({hebrew, arabic});
  }
  std::shared_ptr<plum::SlugFont> hebrew;
  std::shared_ptr<plum::SlugFont> arabic;
};

TEST_F(FallbackTest, CharactersTheFontLacksComeFromTheFirstFallbackThatHasThem) {
  // "ab " + shalom (Hebrew) + " " + salam (Arabic)
  const std::string text = "ab \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD8\xB3\xD9\x84\xD8\xA7\xD9\x85";
  const auto run = font->shape(text);
  int latin = 0;
  int fromHebrew = 0;
  int fromArabic = 0;
  for (const plum::ShapedGlyph& g : run->glyphs) {
    plum::SlugFont* source = font->chainFont(g.font);
    ASSERT_NE(source, nullptr);
    EXPECT_NE(source->data().findGlyph(g.glyph), nullptr);  // built in its own font
    EXPECT_NE(g.glyph, 0U);                                  // nothing missing
    (g.font == 0 ? latin : g.font == 1 ? fromHebrew : fromArabic) += 1;
  }
  EXPECT_EQ(latin, 4);       // a, b and the spaces next to them
  EXPECT_EQ(fromHebrew, 4);  // four letters
  EXPECT_GE(fromArabic, 1);  // joined letters (the font may use ligatures)
  // Each script run is shaped right to left on its own: its clusters run backwards.
  std::vector<std::uint32_t> hebrewClusters;
  for (const plum::ShapedGlyph& g : run->glyphs) {
    if (g.font == 1 && g.cluster < 11) {
      hebrewClusters.push_back(g.cluster);
    }
  }
  EXPECT_TRUE(std::is_sorted(hebrewClusters.rbegin(), hebrewClusters.rend()));
}

TEST_F(FallbackTest, SpacesJoinAFallbackRunOnlyBetweenItsCharacters) {
  // shalom olam (two Hebrew words): one Hebrew run, its space included.
  const auto inside = font->shape("\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D");
  for (const plum::ShapedGlyph& g : inside->glyphs) {
    EXPECT_EQ(g.font, 1U);
  }
}

TEST_F(FallbackTest, MissingEverywhereShowsThePrimaryNotdef) {
  const auto run = font->shape("\xF4\x8F\xBF\xBD");  // U+10FFFD: in no font
  ASSERT_EQ(run->glyphs.size(), 1U);
  EXPECT_EQ(run->glyphs[0].font, 0U);
  EXPECT_EQ(run->glyphs[0].glyph, 0U);
}

TEST_F(FallbackTest, LayoutTagsQuadsWithTheirFont) {
  const auto quads = plum::layoutText(*font, "a\xD7\xA9", {0, 0}, 20.0F);  // a + shin
  ASSERT_EQ(quads.size(), 2U);
  EXPECT_EQ(quads[0].font, 0U);
  EXPECT_EQ(quads[1].font, 1U);
  bool inHebrew = false;
  for (const auto& [index, glyph] : hebrew->data().glyphs) {
    inHebrew = inHebrew || &glyph == quads[1].glyph;
  }
  EXPECT_TRUE(inHebrew);
}

TEST_F(FallbackTest, ChangingTheChainReshapes) {
  const std::string shin = "\xD7\xA9";
  EXPECT_EQ(font->shape(shin)->glyphs[0].font, 1U);
  font->setFallbacks({});
  EXPECT_EQ(font->shape(shin)->glyphs[0].glyph, 0U);  // .notdef again
}

// --- Parts in other fonts ---

// The Arabic font has digits and spaces of other widths than Inter, but no Latin letters.
class FontRangeTest : public TextLayoutTest {
 protected:
  static std::unique_ptr<plum::SlugFont> load(const char* name) {
    return std::make_unique<plum::SlugFont>(plum::FontFace{kFonts / name});
  }
  [[nodiscard]] plum::FontRange part(std::uint32_t begin, std::uint32_t end) const { return {begin, end, other.get()}; }
  std::unique_ptr<plum::SlugFont> other = load("NotoSansArabic-Regular.ttf");
};

TEST_F(FontRangeTest, APartIsShapedInItsFontSpacesIncluded) {
  const std::vector parts{part(2, 5)};  // "1 2"
  const auto run = font->shape("a 1 2 d", {}, parts);
  ASSERT_EQ(run->glyphs.size(), 7U);
  for (const plum::ShapedGlyph& g : run->glyphs) {
    const bool inside = g.cluster >= 2 && g.cluster < 5;
    EXPECT_EQ(font->glyphFont(g.font, parts), inside ? other.get() : font.get()) << g.cluster;
  }
  EXPECT_FLOAT_EQ(run->width, font->shape("a ")->width + other->shape("1 2")->width + font->shape(" d")->width);
  EXPECT_NE(run->width, font->shape("a 1 2 d")->width) << "the plain text is kept apart";
}

TEST_F(FontRangeTest, NoLineEndsWhereOnlyTheFontChanges) {
  // The number and the letter behind it, one word, stay together.
  const std::string text = "Hello 1234m more";
  const std::vector parts{part(6, 10)};
  const float upToNumber = font->shape("Hello ")->width + other->shape("1234")->width;
  const auto lines = plum::wrapLines(*font, text, 20.0F, (upToNumber * 20.0F) + 1.0F, {}, parts);
  ASSERT_GE(lines.size(), 2U);
  EXPECT_EQ(lines[0].end, 6U);
  EXPECT_FLOAT_EQ(plum::narrowestWrap(*font, "a 1234m b", 20.0F, {}, std::vector{part(2, 6)}),
                  (other->shape("1234")->width + font->shape("m")->width) * 20.0F);
}

TEST_F(FontRangeTest, ARightToLeftPhraseAcrossTwoFontsKeepsItsOrder) {
  // shalom olam, the second word in a font of its own: it still stands left of the first.
  const auto first = load("NotoSansHebrew-Regular.ttf");
  const auto second = load("NotoSansHebrew-Regular.ttf");
  const std::string text = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D";
  const auto run = first->shape(text, {}, std::vector{plum::FontRange{9, 17, second.get()}});
  EXPECT_TRUE(run->rtl);
  EXPECT_EQ(run->glyphs.front().cluster, 15U);  // the last letter is leftmost
  EXPECT_EQ(run->glyphs.back().cluster, 0U);
  EXPECT_LT(run->caretAt(10), run->caretAt(2));
}

TEST_F(FontRangeTest, CharactersThePartsFontLacksComeFromTheTexts) {
  const auto hebrew = load("NotoSansHebrew-Regular.ttf");
  const std::vector parts{plum::FontRange{0, 2, hebrew.get()}};
  const auto run = font->shape("ab", {}, parts);
  EXPECT_EQ(font->glyphFont(run->glyphs[0].font, parts), font.get());
  EXPECT_NE(run->glyphs[0].glyph, 0U);
}

TEST_F(FontRangeTest, TheLastPartWinsAndThePartsAreCountedPerLine) {
  const auto third = load("Inter-Regular.otf");
  const std::vector parts{part(0, 5), plum::FontRange{3, 5, third.get()}};
  const auto quads = plum::layoutText(*font, "12\n34", {0, 0}, 20.0F, 1.0F, {}, {}, parts);
  ASSERT_EQ(quads.size(), 4U);
  EXPECT_EQ(font->glyphFont(quads[0].font, parts), other.get());
  EXPECT_EQ(font->glyphFont(quads[2].font, parts), third.get());
  EXPECT_EQ(font->glyphFont(quads[3].font, parts), third.get());
}

TEST_F(FontRangeTest, AReloadedFontShapesItsPartsAnew) {
  const std::vector parts{part(0, 1)};
  EXPECT_FLOAT_EQ(font->shape("7", {}, parts)->width, other->shape("7")->width);
  other->reload(plum::FontFace{kFonts / "NotoSansHebrew-Regular.ttf"});  // no digits
  EXPECT_FLOAT_EQ(font->shape("7", {}, parts)->width, font->shape("7")->width);
}

TEST_F(FontRangeTest, LinesAreAsHighAsTheHighestFontNeeds) {
  const std::vector parts{part(0, 1)};
  const plum::FontMetrics both = plum::lineMetrics(*font, parts);
  EXPECT_EQ(both.ascender, std::max(font->metrics().ascender, other->metrics().ascender));
  EXPECT_EQ(both.descender, std::min(font->metrics().descender, other->metrics().descender));
  const plum::TextMetrics m = plum::measureText(*font, "a\nb", 20.0F, {}, parts);
  EXPECT_FLOAT_EQ(m.height, 2.0F * (both.ascender - both.descender + both.lineGap) * 20.0F);
}

// --- Bidi (right-to-left text) ---

// Hebrew words, UTF-8.
constexpr std::string_view kShalom = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";  // 4 letters, 8 bytes
constexpr std::string_view kOlam = "\xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D";

std::vector<std::uint32_t> clustersOf(const plum::ShapedRun& run) {
  std::vector<std::uint32_t> out;
  for (const plum::ShapedGlyph& g : run.glyphs) {
    out.push_back(g.cluster);
  }
  return out;
}

TEST_F(FallbackTest, AHebrewParagraphRunsRightToLeft) {
  const auto run = font->shape(std::string{kShalom} + " " + std::string{kOlam});
  EXPECT_TRUE(run->rtl);
  // Visual order is the reverse of the logical order: the second word comes first.
  EXPECT_EQ(clustersOf(*run), (std::vector<std::uint32_t>{15, 13, 11, 9, 8, 6, 4, 2, 0}));
  // The first character's caret is at the right edge, the end caret at the left edge.
  EXPECT_NEAR(run->caretAt(0), run->width, 1e-4F);
  EXPECT_NEAR(run->caretAt(17), 0.0F, 1e-4F);
  // Carets move right to left through the text.
  for (std::size_t b = 0; b + 1 < run->boundaries.size(); ++b) {
    EXPECT_GT(run->carets[b], run->carets[b + 1]);
  }
  // Clicking near the right edge puts the caret at the start of the text.
  EXPECT_EQ(run->offsetAt(run->width - 0.01F), 0U);
  EXPECT_EQ(run->offsetAt(0.01F), 17U);
}

TEST_F(FallbackTest, AHebrewWordInsideLatinTextIsReversedInPlace) {
  const std::string text = "ab " + std::string{kShalom} + " cd";  // RTL word at bytes 3..10
  const auto run = font->shape(text);
  EXPECT_FALSE(run->rtl);
  EXPECT_EQ(clustersOf(*run), (std::vector<std::uint32_t>{0, 1, 2, 9, 7, 5, 3, 11, 12, 13}));
  // The Hebrew word's first letter has its caret at the word's right edge, right where
  // the space after it starts.
  EXPECT_NEAR(run->caretAt(3), run->caretAt(11), 1e-4F);
  // Selecting from "b" into the Hebrew word covers two separate visual pieces.
  EXPECT_EQ(run->spans(1, 5).size(), 2U);
}

TEST_F(FallbackTest, LatinInsideAHebrewParagraphAndNumbersKeepTheirOrder) {
  const std::string text = std::string{kShalom} + " abc 123";
  const auto run = font->shape(text);
  EXPECT_TRUE(run->rtl);
  // Visual: "abc 123 <shalom>": digits after a Latin word join it (rule W7), and the
  // left-to-right unit sits to the left of the Hebrew word.
  EXPECT_EQ(clustersOf(*run), (std::vector<std::uint32_t>{9, 10, 11, 12, 13, 14, 15, 8, 6, 4, 2, 0}));
  // Digits right after Hebrew stay a left-to-right number inside the right-to-left text.
  const auto number = font->shape(std::string{kShalom} + " 123");
  EXPECT_EQ(clustersOf(*number), (std::vector<std::uint32_t>{9, 10, 11, 8, 6, 4, 2, 0}));
}

TEST_F(FallbackTest, WrappingRightToLeftTextUsesPositiveWidths) {
  const std::string text = std::string{kShalom} + " " + std::string{kOlam};
  const auto lines = plum::wrapLines(*font, text, 20.0F, 0.0F);
  ASSERT_EQ(lines.size(), 1U);
  EXPECT_NEAR(lines[0].width, font->shape(text)->width * 20.0F, 1e-3F);
  const auto wrapped = plum::wrapLines(*font, text, 20.0F, font->shape(kShalom)->width * 25.0F);
  ASSERT_EQ(wrapped.size(), 2U);
  EXPECT_EQ(wrapped[1].start, kShalom.size() + 1);
}

TEST_F(FallbackTest, AParagraphTakesTheDirectionItIsGiven) {
  using plum::TextDirection;
  // The full stop stands at the end of the line, which is on the left in right-to-left text.
  EXPECT_EQ(clustersOf(*font->shape("ab.")), (std::vector<std::uint32_t>{0, 1, 2}));
  const auto run = font->shape("ab.", {}, {}, {TextDirection::RightToLeft});
  EXPECT_TRUE(run->rtl);
  EXPECT_EQ(clustersOf(*run), (std::vector<std::uint32_t>{2, 0, 1}));
  EXPECT_TRUE(font->shape("12", {}, {}, {TextDirection::RightToLeft})->rtl);
  EXPECT_TRUE(font->shape("", {}, {}, {TextDirection::RightToLeft})->rtl);
  const std::string hebrewFirst = std::string{kShalom} + " ab";
  const auto forced = font->shape(hebrewFirst, {}, {}, {TextDirection::LeftToRight});
  EXPECT_FALSE(forced->rtl);
  EXPECT_EQ(clustersOf(*forced), (std::vector<std::uint32_t>{6, 4, 2, 0, 8, 9, 10}));
  EXPECT_TRUE(font->shape(hebrewFirst)->rtl) << "kept apart in the cache";
  // For every line of a text.
  const auto quads = plum::layoutText(*font, "ab.\nab.", {0, 0}, 20.0F, 1.0F, {}, {}, {}, {TextDirection::RightToLeft});
  ASSERT_EQ(quads.size(), 6U);
  EXPECT_EQ(quads[0].cluster, 2U);
  EXPECT_EQ(quads[3].cluster, 6U);
  EXPECT_FLOAT_EQ(plum::measureText(*font, "ab.", 20.0F, {}, {}, TextDirection::RightToLeft).width, run->width * 20.0F);
}

TEST_F(FallbackTest, WrappedLinesKeepTheOrderOfTheirParagraph) {
  using plum::TextDirection;
  const std::string shalom{kShalom};
  const std::string olam{kOlam};
  const std::vector<std::string> texts{
      shalom + " one two three. four 12 " + olam + ", five",
      "one " + shalom + " 12 " + olam + " (" + shalom + ") two " + olam + " three!",
      "12 34, 56 - 78 " + shalom,
      "one two three four five six",
      "one\n" + shalom + " two three four " + olam,
  };
  for (const std::string& text : texts) {
    for (const TextDirection direction : {TextDirection::Auto, TextDirection::LeftToRight, TextDirection::RightToLeft}) {
      for (float width = 20.0F; width < 300.0F; width += 13.0F) {
        for (const plum::TextLine& line : plum::wrapLines(*font, text, 20.0F, width, {}, {}, direction)) {
          const std::size_t start = line.start == 0 ? 0 : text.rfind('\n', line.start - 1) + 1;  // npos + 1 is 0
          const std::string_view paragraphText = std::string_view{text}.substr(start, text.find('\n', start) - start);
          const auto paragraph = font->shape(paragraphText, {}, {}, {direction});
          const std::string_view visible = plum::withoutTrailingSpaces(std::string_view{text}.substr(line.start, line.end - line.start));
          const auto run = font->shape(visible, {}, {}, line.order());
          EXPECT_EQ(line.rtl, paragraph->rtl) << text << " at " << width;
          EXPECT_EQ(run->rtl, paragraph->rtl) << text << " at " << width;
          if (paragraph->levels.empty()) {
            EXPECT_EQ(line.direction, direction) << "keys as without a direction";
            EXPECT_TRUE(line.levels.empty());
            continue;
          }
          const auto levelAt = [](const plum::ShapedRun& of, std::size_t byte) {
            const auto character = std::ranges::lower_bound(of.boundaries, byte) - of.boundaries.begin();
            return of.levels.empty() ? 0 : static_cast<int>(of.levels[static_cast<std::size_t>(character)]);
          };
          for (std::size_t i = 0; i + 1 < run->boundaries.size(); ++i) {
            EXPECT_EQ(levelAt(*run, run->boundaries[i]), levelAt(*paragraph, line.start - start + run->boundaries[i]))
                << text << " at " << width << ", line from " << line.start << ", byte " << run->boundaries[i];
          }
        }
      }
    }
  }
}

TEST_F(FallbackTest, WrappingLeftToRightTextShapesNoLineTwice) {
  const std::string text = "one two three four";
  const auto lines = plum::wrapLines(*font, text, 20.0F, 60.0F);
  ASSERT_GT(lines.size(), 1U);
  for (const plum::TextLine& line : lines) {
    (void)font->shape(std::string_view{text}.substr(line.start, line.end - line.start));
  }
  font->resetShapeCacheStats();
  for (const plum::TextLine& line : lines) {
    (void)font->shape(std::string_view{text}.substr(line.start, line.end - line.start), {}, {}, line.order());
  }
  EXPECT_EQ(font->shapeCacheStats().misses, 0U);
}

TEST_F(TextLayoutTest, CaretsFollowTheShapedAdvances) {
  const auto run = font->shape("AVA");
  float pen = 0.0F;
  for (std::size_t i = 0; i < run->glyphs.size(); ++i) {
    EXPECT_FLOAT_EQ(run->caretAt(i), pen);  // one glyph per character here
    pen += run->glyphs[i].advance;
  }
  EXPECT_FLOAT_EQ(run->caretAt(3), run->width);
}

TEST(CodeFont, EveryCharacterIsAsWideAndStandsAlone) {
  plum::SlugFont code{plum::FontFace{kFonts / "JetBrainsMonoNL-Regular.ttf"}};
  const float width = code.shape("i")->width;
  for (const char* text : {"W", ".", "0", "{", " "}) {
    EXPECT_FLOAT_EQ(code.shape(text)->width, width) << text;
  }
  EXPECT_EQ(code.shape("a->b != c")->glyphs.size(), 9U);  // no ligatures
}

}  // namespace
