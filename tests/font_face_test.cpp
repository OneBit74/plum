// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "plum/text/font_face.hpp"
#include "test_paths.hpp"

namespace {

using plum::FontFace;
using plum::QuadCurve;

const std::filesystem::path kFonts = plum::testing_support::testAssets() / "fonts";

glm::vec2 quadPoint(const QuadCurve& c, float t) {
  const float u = 1.0F - t;
  return (u * u * c.p0) + (2.0F * u * t * c.p1) + (t * t * c.p2);
}

glm::vec2 cubicPoint(glm::vec2 p0, glm::vec2 c1, glm::vec2 c2, glm::vec2 p3, float t) {
  const float u = 1.0F - t;
  return (u * u * u * p0) + (3.0F * u * u * t * c1) + (3.0F * u * t * t * c2) + (t * t * t * p3);
}

class FontFaceTest : public ::testing::TestWithParam<const char*> {
 protected:
  FontFace face{kFonts / GetParam()};
};

TEST_P(FontFaceTest, ReportsPlausibleMetrics) {
  const plum::FontMetrics& m = face.metrics();
  EXPECT_GT(m.unitsPerEm, 0.0F);
  EXPECT_GT(m.ascender, 0.5F);
  EXPECT_LT(m.descender, 0.0F);
  EXPECT_GT(m.capHeight, 0.5F);
  EXPECT_LT(m.capHeight, m.ascender);
}

TEST_P(FontFaceTest, ContoursAreClosedAndConnected) {
  for (const char32_t c : U"AOag@&%8") {
    if (c == 0) {
      continue;
    }
    const plum::GlyphOutline outline = face.loadGlyph(face.glyphIndex(c));
    ASSERT_FALSE(outline.contours.empty()) << "glyph " << static_cast<int>(c);
    for (const auto& contour : outline.contours) {
      for (std::size_t i = 0; i < contour.size(); ++i) {
        const QuadCurve& next = contour[(i + 1) % contour.size()];
        EXPECT_EQ(contour[i].p2, next.p0) << "glyph " << static_cast<int>(c) << " curve " << i;
      }
    }
  }
}

TEST_P(FontFaceTest, SpaceHasAdvanceButNoOutline) {
  const plum::GlyphOutline space = face.loadGlyph(face.glyphIndex(U' '));
  EXPECT_TRUE(space.contours.empty());
  EXPECT_GT(space.advance, 0.1F);
}

TEST_P(FontFaceTest, MissingCodePointMapsToNotdef) {
  EXPECT_EQ(face.glyphIndex(U'\U0010FFFD'), 0U);
}

INSTANTIATE_TEST_SUITE_P(Inter, FontFaceTest,
                         ::testing::Values("Inter-Regular.ttf", "Inter-Regular.otf"));

TEST(FontFaceFormatsTest, TrueTypeAndCffAgreeOnMetricsAndAdvances) {
  const FontFace ttf{kFonts / "Inter-Regular.ttf"};
  const FontFace otf{kFonts / "Inter-Regular.otf"};
  EXPECT_NEAR(ttf.metrics().capHeight, otf.metrics().capHeight, 1e-3F);
  for (const char32_t c : U"AOag ") {
    if (c == 0) {
      continue;
    }
    EXPECT_NEAR(ttf.loadGlyph(ttf.glyphIndex(c)).advance, otf.loadGlyph(otf.glyphIndex(c)).advance,
                1e-3F);
  }
}

// A copy of a test font whose OS/2 table gives no x-height.
std::filesystem::path withoutXHeight(const std::string& name) {
  std::ifstream in(kFonts / name, std::ios::binary);
  std::vector<char> bytes{std::istreambuf_iterator<char>(in), {}};
  const auto number = [&](std::size_t at, int size) {
    std::uint32_t value = 0;
    for (int i = 0; i < size; ++i) {
      value = (value << 8U) | static_cast<unsigned char>(bytes.at(at + static_cast<std::size_t>(i)));
    }
    return value;
  };
  for (std::size_t record = 12; record < 12 + (std::size_t{16} * number(4, 2)); record += 16) {
    if (std::string(&bytes.at(record), 4) == "OS/2") {
      const std::size_t xHeight = number(record + 8, 4) + 86;
      bytes.at(xHeight) = 0;
      bytes.at(xHeight + 1) = 0;
    }
  }
  std::filesystem::path path = std::filesystem::temp_directory_path() / ("plum-no-x-height-" + name);
  std::ofstream(path, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  return path;
}

TEST(FontFaceTest, XHeightComesFromTheTableElseFromTheLetter) {
  const float given = FontFace{kFonts / "Inter-Regular.ttf"}.metrics().xHeight;
  EXPECT_NEAR(given, 1118.0F / 2048.0F, 1e-4F);
  const std::filesystem::path measured = withoutXHeight("Inter-Regular.ttf");
  EXPECT_NEAR(FontFace{measured}.metrics().xHeight, given, 2e-3F);
  std::filesystem::remove(measured);
  const std::filesystem::path neither = withoutXHeight("NotoSansHebrew-Regular.ttf");  // has no "x"
  EXPECT_EQ(FontFace{neither}.metrics().xHeight, 0.0F);
  std::filesystem::remove(neither);
}

TEST(FontFaceTest, ThrowsForMissingFile) {
  EXPECT_THROW(FontFace{kFonts / "does-not-exist.ttf"}, std::runtime_error);
}

// A folder opens like a file on macOS and Linux, and fails when it is read.
TEST(FontFaceTest, SaysWhenAFileCannotBeRead) {
  try {
    const FontFace face{kFonts};
    FAIL() << "a folder is no font";
  } catch (const std::runtime_error& error) {
    EXPECT_NE(std::string{error.what()}.find("cannot read font"), std::string::npos) << error.what();
  }
}

TEST(CubicToQuadraticTest, StaysWithinToleranceAndKeepsEndpointsExact) {
  const glm::vec2 p0{0.0F, 0.0F};
  const glm::vec2 c1{0.1F, 0.9F};
  const glm::vec2 c2{0.9F, -0.4F};
  const glm::vec2 p3{1.0F, 0.5F};
  constexpr float kTolerance = 1.0F / 4096.0F;

  std::vector<QuadCurve> pieces;
  plum::appendCubicAsQuadratics(p0, c1, c2, p3, kTolerance, pieces);
  ASSERT_GT(pieces.size(), 1U);
  EXPECT_EQ(pieces.front().p0, p0);
  EXPECT_EQ(pieces.back().p2, p3);

  // Pieces split the parameter range evenly, so compare at matching parameters. That
  // distance bounds the geometric deviation from above.
  const auto n = static_cast<float>(pieces.size());
  float worst = 0.0F;
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    if (i + 1 < pieces.size()) {
      EXPECT_EQ(pieces[i].p2, pieces[i + 1].p0);
    }
    for (int s = 0; s <= 16; ++s) {
      const float local = static_cast<float>(s) / 16.0F;
      const float global = (static_cast<float>(i) + local) / n;
      worst = std::max(worst, glm::length(quadPoint(pieces[i], local) -
                                          cubicPoint(p0, c1, c2, p3, global)));
    }
  }
  EXPECT_LE(worst, kTolerance);
}

TEST(CubicToQuadraticTest, NearlyQuadraticCubicNeedsOnePiece) {
  // Degree-elevated quadratic: exactly representable, so one piece suffices.
  const glm::vec2 q0{0.0F, 0.0F};
  const glm::vec2 q1{0.5F, 1.0F};
  const glm::vec2 q2{1.0F, 0.0F};
  std::vector<QuadCurve> pieces;
  plum::appendCubicAsQuadratics(q0, q0 + ((2.0F / 3.0F) * (q1 - q0)),
                                  q2 + ((2.0F / 3.0F) * (q1 - q2)), q2, 1.0F / 4096.0F, pieces);
  ASSERT_EQ(pieces.size(), 1U);
  EXPECT_NEAR(pieces[0].p1.x, q1.x, 1e-6F);
  EXPECT_NEAR(pieces[0].p1.y, q1.y, 1e-6F);
}

}  // namespace
