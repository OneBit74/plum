// SPDX-License-Identifier: MPL-2.0 AND MIT
#pragma once

// CPU port of the Slug reference pixel shader (SlugPixelShader.hlsl), used to check that
// the packed curve and band textures render correctly. Kept line-for-line close to the
// HLSL so it can also serve as a reference when porting the shader to bgfx.
//
// Slug shader code Copyright 2017 by Eric Lengyel, MIT License
// (see licenses/Slug-LICENSE-MIT.txt). https://github.com/EricLengyel/Slug

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

#include <glm/glm.hpp>
#include <glm/gtc/packing.hpp>

#include "plum/text/slug_font_data.hpp"

namespace plum::slug_reference {

constexpr int kLogBandTextureWidth = 12;
static_assert((1 << kLogBandTextureWidth) == SlugFontData::kTextureWidth);

inline float saturate(float v) { return std::clamp(v, 0.0F, 1.0F); }

inline glm::vec4 loadCurve(const SlugFontData& font, glm::ivec2 loc) {
  const std::uint16_t* t =
      &font.curveTexels[((static_cast<std::size_t>(loc.y) * SlugFontData::kTextureWidth) +
                         static_cast<std::size_t>(loc.x)) * 4];
  return {glm::unpackHalf1x16(t[0]), glm::unpackHalf1x16(t[1]), glm::unpackHalf1x16(t[2]),
          glm::unpackHalf1x16(t[3])};
}

inline glm::uvec2 loadBand(const SlugFontData& font, glm::ivec2 loc) {
  const std::uint16_t* t =
      &font.bandTexels[((static_cast<std::size_t>(loc.y) * SlugFontData::kTextureWidth) +
                        static_cast<std::size_t>(loc.x)) * 2];
  return {t[0], t[1]};
}

inline std::uint32_t calcRootCode(float y1, float y2, float y3) {
  const std::uint32_t i1 = std::bit_cast<std::uint32_t>(y1) >> 31U;
  const std::uint32_t i2 = std::bit_cast<std::uint32_t>(y2) >> 30U;
  const std::uint32_t i3 = std::bit_cast<std::uint32_t>(y3) >> 29U;

  std::uint32_t shift = (i2 & 2U) | (i1 & ~2U);
  shift = (i3 & 4U) | (shift & ~4U);
  return (0x2E74U >> shift) & 0x0101U;
}

inline glm::vec2 solveHorizPoly(glm::vec4 p12, glm::vec2 p3) {
  const glm::vec2 a = glm::vec2(p12.x, p12.y) - (glm::vec2(p12.z, p12.w) * 2.0F) + p3;
  const glm::vec2 b = glm::vec2(p12.x, p12.y) - glm::vec2(p12.z, p12.w);
  const float ra = 1.0F / a.y;
  const float rb = 0.5F / b.y;

  const float d = std::sqrt(std::max((b.y * b.y) - (a.y * p12.y), 0.0F));
  float t1 = (b.y - d) * ra;
  float t2 = (b.y + d) * ra;
  if (std::abs(a.y) < 1.0F / 65536.0F) {
    t1 = t2 = p12.y * rb;
  }
  return {(((a.x * t1) - (b.x * 2.0F)) * t1) + p12.x, (((a.x * t2) - (b.x * 2.0F)) * t2) + p12.x};
}

inline glm::vec2 solveVertPoly(glm::vec4 p12, glm::vec2 p3) {
  const glm::vec2 a = glm::vec2(p12.x, p12.y) - (glm::vec2(p12.z, p12.w) * 2.0F) + p3;
  const glm::vec2 b = glm::vec2(p12.x, p12.y) - glm::vec2(p12.z, p12.w);
  const float ra = 1.0F / a.x;
  const float rb = 0.5F / b.x;

  const float d = std::sqrt(std::max((b.x * b.x) - (a.x * p12.x), 0.0F));
  float t1 = (b.x - d) * ra;
  float t2 = (b.x + d) * ra;
  if (std::abs(a.x) < 1.0F / 65536.0F) {
    t1 = t2 = p12.x * rb;
  }
  return {(((a.y * t1) - (b.y * 2.0F)) * t1) + p12.y, (((a.y * t2) - (b.y * 2.0F)) * t2) + p12.y};
}

inline glm::ivec2 calcBandLoc(glm::ivec2 glyphLoc, std::uint32_t offset) {
  glm::ivec2 bandLoc{glyphLoc.x + static_cast<int>(offset), glyphLoc.y};
  bandLoc.y += bandLoc.x >> kLogBandTextureWidth;
  bandLoc.x &= (1 << kLogBandTextureWidth) - 1;
  return bandLoc;
}

inline float calcCoverage(float xcov, float ycov, float xwgt, float ywgt) {
  const float coverage =
      std::max(std::abs((xcov * xwgt) + (ycov * ywgt)) / std::max(xwgt + ywgt, 1.0F / 65536.0F),
               std::min(std::abs(xcov), std::abs(ycov)));
  return saturate(coverage);  // nonzero fill rule
}

/// Coverage in [0, 1] of the pixel at `renderCoord` (em space). The shader derives
/// pixelsPerEm from fwidth(); here it is a parameter (large values give hard edges).
inline float render(const SlugFontData& font, const SlugGlyph& glyph, glm::vec2 renderCoord,
                    glm::vec2 pixelsPerEm) {
  const glm::ivec2 bandMax{glyph.bandMaxX, glyph.bandMaxY};
  const glm::ivec2 bandIndex = glm::clamp(
      glm::ivec2((renderCoord * glm::vec2(glyph.bandTransform.x, glyph.bandTransform.y)) +
                 glm::vec2(glyph.bandTransform.z, glyph.bandTransform.w)),
      glm::ivec2(0), bandMax);
  const glm::ivec2 glyphLoc{glyph.bandLocX, glyph.bandLocY};
  const glm::vec4 rc{renderCoord, renderCoord};

  float xcov = 0.0F;
  float xwgt = 0.0F;
  const glm::uvec2 hbandData = loadBand(font, {glyphLoc.x + bandIndex.y, glyphLoc.y});
  const glm::ivec2 hbandLoc = calcBandLoc(glyphLoc, hbandData.y);
  for (int curveIndex = 0; curveIndex < static_cast<int>(hbandData.x); ++curveIndex) {
    const glm::ivec2 curveLoc{loadBand(font, {hbandLoc.x + curveIndex, hbandLoc.y})};
    const glm::vec4 p12 = loadCurve(font, curveLoc) - rc;
    const glm::vec2 p3 = glm::vec2(loadCurve(font, {curveLoc.x + 1, curveLoc.y})) - renderCoord;

    if (std::max(std::max(p12.x, p12.z), p3.x) * pixelsPerEm.x < -0.5F) {
      break;
    }
    const std::uint32_t code = calcRootCode(p12.y, p12.w, p3.y);
    if (code != 0U) {
      const glm::vec2 r = solveHorizPoly(p12, p3) * pixelsPerEm.x;
      if ((code & 1U) != 0U) {
        xcov += saturate(r.x + 0.5F);
        xwgt = std::max(xwgt, saturate(1.0F - (std::abs(r.x) * 2.0F)));
      }
      if (code > 1U) {
        xcov -= saturate(r.y + 0.5F);
        xwgt = std::max(xwgt, saturate(1.0F - (std::abs(r.y) * 2.0F)));
      }
    }
  }

  float ycov = 0.0F;
  float ywgt = 0.0F;
  const glm::uvec2 vbandData =
      loadBand(font, {glyphLoc.x + bandMax.y + 1 + bandIndex.x, glyphLoc.y});
  const glm::ivec2 vbandLoc = calcBandLoc(glyphLoc, vbandData.y);
  for (int curveIndex = 0; curveIndex < static_cast<int>(vbandData.x); ++curveIndex) {
    const glm::ivec2 curveLoc{loadBand(font, {vbandLoc.x + curveIndex, vbandLoc.y})};
    const glm::vec4 p12 = loadCurve(font, curveLoc) - rc;
    const glm::vec2 p3 = glm::vec2(loadCurve(font, {curveLoc.x + 1, curveLoc.y})) - renderCoord;

    if (std::max(std::max(p12.y, p12.w), p3.y) * pixelsPerEm.y < -0.5F) {
      break;
    }
    const std::uint32_t code = calcRootCode(p12.x, p12.z, p3.x);
    if (code != 0U) {
      const glm::vec2 r = solveVertPoly(p12, p3) * pixelsPerEm.y;
      if ((code & 1U) != 0U) {
        ycov -= saturate(r.x + 0.5F);
        ywgt = std::max(ywgt, saturate(1.0F - (std::abs(r.x) * 2.0F)));
      }
      if (code > 1U) {
        ycov += saturate(r.y + 0.5F);
        ywgt = std::max(ywgt, saturate(1.0F - (std::abs(r.y) * 2.0F)));
      }
    }
  }

  return calcCoverage(xcov, ycov, xwgt, ywgt);
}

/// The shader's last step: stem darkening of small text (see stemDarkening()).
inline float darken(float coverage, float amount) {
  return coverage + (amount * coverage * (1.0F - coverage));
}

}  // namespace plum::slug_reference
