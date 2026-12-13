#include <gtest/gtest.h>

#include <memory>
#include <tuple>

#include "engine/text/text_layout.hpp"
#include "engine/text/utf8.hpp"

namespace {

const std::filesystem::path kFonts = ENGINE_TEST_ASSETS_DIR "/fonts";

TEST(Utf8Test, DecodesOneToFourByteSequences) {
  EXPECT_EQ(engine::decodeUtf8("A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80"), U"Aé€\U0001F600");
}

TEST(Utf8Test, ReplacesMalformedInput) {
  EXPECT_EQ(engine::decodeUtf8("\x80"), U"�");                // stray continuation
  EXPECT_EQ(engine::decodeUtf8("\xC0\xAF"), U"�");            // overlong
  EXPECT_EQ(engine::decodeUtf8("\xED\xA0\x80"), U"�");        // surrogate
  EXPECT_EQ(engine::decodeUtf8("\xE2\x82"), U"�");            // truncated
  EXPECT_EQ(engine::decodeUtf8("\xE2\x82" "A"), U"�A");       // cut short, A survives
  EXPECT_EQ(engine::decodeUtf8("\xF4\x90\x80\x80"), U"�");    // past U+10FFFF
}

TEST(Utf8Test, EncodesAndRoundTrips) {
  std::string text;
  for (const char32_t c : U"A\u00E9\u20AC\U0001F600") {
    if (c != 0) {
      engine::appendUtf8(text, c);
    }
  }
  EXPECT_EQ(text, "A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");
  EXPECT_EQ(engine::decodeUtf8(text), U"A\u00E9\u20AC\U0001F600");

  std::string bad;
  engine::appendUtf8(bad, 0xD800);
  EXPECT_EQ(engine::decodeUtf8(bad), U"\uFFFD");
}

TEST(Utf8Test, PopBackRemovesWholeCodePoints) {
  std::string text = "a\xC3\xA9\xF0\x9F\x98\x80";
  engine::popBackUtf8(text);
  EXPECT_EQ(text, "a\xC3\xA9");
  engine::popBackUtf8(text);
  EXPECT_EQ(text, "a");
  engine::popBackUtf8(text);
  engine::popBackUtf8(text);  // empty: no-op
  EXPECT_EQ(text, "");
}

class TextLayoutTest : public ::testing::Test {
 protected:
  void SetUp() override {
    font = std::make_unique<engine::SlugFont>(engine::FontFace{kFonts / "Inter-Regular.ttf"},
                                              std::u32string_view{U"Hi Ab"});
  }
  // Pen advance of `text` as shaped (kerning included), in pixels.
  float shapedWidth(std::string_view text, float size) { return font->shape(text)->width * size; }
  std::unique_ptr<engine::SlugFont> font;
};

TEST_F(TextLayoutTest, AdvancesThePenAndSkipsEmptyGlyphs) {
  constexpr float kSize = 20.0F;
  const auto quads = engine::layoutText(*font, "Hi H", {100.0F, 50.0F}, kSize);
  ASSERT_EQ(quads.size(), 3U);  // the space advances but draws nothing
  // The third glyph starts where the shaped "Hi " ends (its own bounds offset aside).
  EXPECT_NEAR(quads[2].screenMin.x - quads[0].screenMin.x, shapedWidth("Hi ", kSize), 1e-3F);
}

TEST_F(TextLayoutTest, MapsEmSpaceToPixelsWithDilation) {
  constexpr float kSize = 32.0F;
  const glm::vec2 origin{10.0F, 100.0F};
  const auto quads = engine::layoutText(*font, "H", origin, kSize);
  ASSERT_EQ(quads.size(), 1U);
  const engine::GlyphQuad& q = quads[0];

  // Corners satisfy screen = origin + em * size, with y flipped.
  EXPECT_FLOAT_EQ(q.screenMin.x, origin.x + (q.emMin.x * kSize));
  EXPECT_FLOAT_EQ(q.screenMax.x, origin.x + (q.emMax.x * kSize));
  EXPECT_FLOAT_EQ(q.screenMin.y, origin.y - (q.emMax.y * kSize));
  EXPECT_FLOAT_EQ(q.screenMax.y, origin.y - (q.emMin.y * kSize));
  // The quad is the glyph bounds grown by kGlyphDilationPixels on every side.
  const glm::vec4& b = q.glyph->bounds;
  EXPECT_NEAR((b.x - q.emMin.x) * kSize, engine::kGlyphDilationPixels, 1e-4F);
  EXPECT_NEAR((q.emMax.y - b.w) * kSize, engine::kGlyphDilationPixels, 1e-4F);
}

TEST_F(TextLayoutTest, DilationGrowsWhenTheTextWillBeShrunk) {
  constexpr float kSize = 32.0F;
  const auto normal = engine::layoutText(*font, "H", {0.0F, 0.0F}, kSize);
  const auto shrunk = engine::layoutText(*font, "H", {0.0F, 0.0F}, kSize, /*minScale=*/0.25F);
  const glm::vec4& b = normal[0].glyph->bounds;
  // Drawn at a quarter size, 4 layout pixels are needed for 1 pixel on screen.
  EXPECT_NEAR((b.x - shrunk[0].emMin.x) * kSize * 0.25F, engine::kGlyphDilationPixels, 1e-4F);
  EXPECT_LT(shrunk[0].emMin.x, normal[0].emMin.x);
}

TEST_F(TextLayoutTest, NewlineReturnsToOriginOneLineLower) {
  constexpr float kSize = 10.0F;
  const auto quads = engine::layoutText(*font, "H\nH", {5.0F, 20.0F}, kSize);
  ASSERT_EQ(quads.size(), 2U);
  const engine::FontMetrics& m = font->metrics();
  EXPECT_FLOAT_EQ(quads[1].screenMin.x, quads[0].screenMin.x);
  EXPECT_NEAR(quads[1].screenMin.y - quads[0].screenMin.y,
              (m.ascender - m.descender + m.lineGap) * kSize, 1e-4F);
}

TEST_F(TextLayoutTest, MeasuresWhatLayoutPlaces) {
  constexpr float kSize = 20.0F;
  const engine::TextMetrics m = engine::measureText(*font, "Hi H", kSize);
  EXPECT_FLOAT_EQ(m.width, shapedWidth("Hi H", kSize));
  EXPECT_FLOAT_EQ(m.ascent, font->metrics().ascender * kSize);
  EXPECT_FLOAT_EQ(m.height, m.lineHeight);

  const engine::TextMetrics two = engine::measureText(*font, "Hi\nH", kSize);
  EXPECT_FLOAT_EQ(two.height, 2.0F * two.lineHeight);
  EXPECT_FLOAT_EQ(two.width, shapedWidth("Hi", kSize));
}

TEST_F(TextLayoutTest, CharactersTheFontLacksShowNotdef) {
  const auto quads = engine::layoutText(*font, "\xF4\x8F\xBF\xBD", {0.0F, 0.0F}, 16.0F);  // U+10FFFD
  ASSERT_EQ(quads.size(), 1U);
  EXPECT_EQ(quads[0].glyph, font->data().findGlyph(0));
}

// --- Shaping (HarfBuzz) ---

TEST_F(TextLayoutTest, KerningPullsPairsTogether) {
  // Inter kerns "AV" (and "To"): the pair is narrower than its letters' plain advances.
  const engine::FontFace face{kFonts / "Inter-Regular.ttf"};
  for (const auto& [pair, a, b] : {std::tuple{"AV", U'A', U'V'}, std::tuple{"To", U'T', U'o'}}) {
    const float plain = face.loadGlyph(face.glyphIndex(a)).advance + face.loadGlyph(face.glyphIndex(b)).advance;
    EXPECT_LT(font->shape(pair)->width, plain - 0.01F) << pair;
  }
}

TEST_F(TextLayoutTest, BuildsTheGlyphsShapingPicks) {
  const std::uint64_t before = font->version();
  const auto run = font->shape("Zebra");
  EXPECT_GT(font->version(), before);
  for (const engine::ShapedGlyph& g : run->glyphs) {
    EXPECT_NE(font->data().findGlyph(g.glyph), nullptr);
  }
  EXPECT_EQ(font->shape("Zebra"), run);  // cached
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
  EXPECT_FLOAT_EQ(engine::measureText(*font, "1111", 10.0F, "tnum").width,
                  font->shape("1111", "tnum")->width * 10.0F);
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

}  // namespace
