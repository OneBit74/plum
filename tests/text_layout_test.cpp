#include <gtest/gtest.h>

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
    const engine::FontFace face{kFonts / "Inter-Regular.ttf"};
    font = engine::buildSlugFontData(face, std::u32string_view{U"Hi Ab"});
  }
  engine::SlugFontData font;
};

TEST_F(TextLayoutTest, AdvancesThePenAndSkipsEmptyGlyphs) {
  constexpr float kSize = 20.0F;
  const auto quads = engine::layoutText(font, U"Hi H", {100.0F, 50.0F}, kSize);
  ASSERT_EQ(quads.size(), 3U);  // the space advances but draws nothing

  const float hAdvance = font.find(U'H')->advance * kSize;
  const float iAdvance = font.find(U'i')->advance * kSize;
  const float spaceAdvance = font.find(U' ')->advance * kSize;
  EXPECT_FLOAT_EQ(quads[2].screenMin.x - quads[0].screenMin.x,
                  hAdvance + iAdvance + spaceAdvance);
}

TEST_F(TextLayoutTest, MapsEmSpaceToPixelsWithDilation) {
  constexpr float kSize = 32.0F;
  const glm::vec2 origin{10.0F, 100.0F};
  const auto quads = engine::layoutText(font, U"H", origin, kSize);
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
  const auto normal = engine::layoutText(font, U"H", {0.0F, 0.0F}, kSize);
  const auto shrunk = engine::layoutText(font, U"H", {0.0F, 0.0F}, kSize, /*minScale=*/0.25F);
  const glm::vec4& b = normal[0].glyph->bounds;
  // Drawn at a quarter size, 4 layout pixels are needed for 1 pixel on screen.
  EXPECT_NEAR((b.x - shrunk[0].emMin.x) * kSize * 0.25F, engine::kGlyphDilationPixels, 1e-4F);
  EXPECT_LT(shrunk[0].emMin.x, normal[0].emMin.x);
}

TEST_F(TextLayoutTest, NewlineReturnsToOriginOneLineLower) {
  constexpr float kSize = 10.0F;
  const auto quads = engine::layoutText(font, U"H\nH", {5.0F, 20.0F}, kSize);
  ASSERT_EQ(quads.size(), 2U);
  const engine::FontMetrics& m = font.metrics;
  EXPECT_FLOAT_EQ(quads[1].screenMin.x, quads[0].screenMin.x);
  EXPECT_NEAR(quads[1].screenMin.y - quads[0].screenMin.y,
              (m.ascender - m.descender + m.lineGap) * kSize, 1e-4F);
}

TEST_F(TextLayoutTest, MeasuresWhatLayoutPlaces) {
  constexpr float kSize = 20.0F;
  const engine::TextMetrics m = engine::measureText(font, U"Hi H", kSize);
  const float expected = (font.find(U'H')->advance * 2.0F + font.find(U'i')->advance +
                          font.find(U' ')->advance) * kSize;
  EXPECT_FLOAT_EQ(m.width, expected);
  EXPECT_FLOAT_EQ(m.ascent, font.metrics.ascender * kSize);
  EXPECT_FLOAT_EQ(m.height, m.lineHeight);

  const engine::TextMetrics two = engine::measureText(font, U"Hi\nH", kSize);
  EXPECT_FLOAT_EQ(two.height, 2.0F * two.lineHeight);
  EXPECT_FLOAT_EQ(two.width, (font.find(U'H')->advance + font.find(U'i')->advance) * kSize);
}

TEST_F(TextLayoutTest, UnbuiltCodePointsFallBackToNotdef) {
  const auto quads = engine::layoutText(font, U"€", {0.0F, 0.0F}, 16.0F);
  ASSERT_EQ(quads.size(), 1U);
  EXPECT_EQ(quads[0].glyph, font.find(U'\0'));
}

}  // namespace
