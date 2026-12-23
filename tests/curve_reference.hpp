// SPDX-License-Identifier: MPL-2.0
#pragma once

// CPU port of the curve shader (render/shaders/curve_fragment.sh) for tests: what one stroke
// piece adds at a point, and a whole draw list's curves composited into an image. Keep in
// step with the shader.

#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "plum/render/draw_list.hpp"
#include "plum/render/path.hpp"

namespace plum::curve_reference {

inline glm::vec4 unpack(std::uint32_t abgr) {
  return glm::vec4{static_cast<float>(abgr & 0xffU), static_cast<float>((abgr >> 8U) & 0xffU),
                   static_cast<float>((abgr >> 16U) & 0xffU), static_cast<float>(abgr >> 24U)} /
         255.0F;
}

inline float cross2(glm::vec2 a, glm::vec2 b) { return (a.x * b.y) - (a.y * b.x); }

inline glm::vec2 safeNormalize(glm::vec2 v, glm::vec2 fallback) {
  const float l = glm::length(v);
  return l > 1e-12F ? v / l : fallback;
}

inline float bandCoverage(float d, float w, float pixel) {
  const float h = 0.5F * pixel;
  return std::clamp((std::min(w, d + h) - std::max(-w, d - h)) / pixel, 0.0F, 1.0F);
}

inline float halfPlaneCoverage(glm::vec4 plane, glm::vec2 p, float pixel) {
  const float outside = glm::dot(p, glm::vec2{plane}) - plane.z;
  if (plane.w > 1.5F) {
    return std::clamp(0.5F - (outside / pixel), 0.0F, 1.0F);
  }
  if (plane.w > 0.5F) {
    return outside > 0.0F ? 0.0F : 1.0F;
  }
  return 1.0F;
}

inline float intervalDistance(float x, float lo, float hi) { return std::max(lo - x, x - hi); }

/// The premultiplied color the piece draws at local position `p` (path units, relative to
/// its start), `pixel` path units per window pixel. Clips are not applied.
inline glm::vec4 pieceColor(const CurveVertex& v, glm::vec2 p, float pixel) {
  const glm::vec2 b1{v.curve.x, v.curve.y};
  const glm::vec2 c1{v.curve.z, v.curve.w};
  const auto found = quadraticDistance(p, QuadCurve{{0.0F, 0.0F}, b1, c1});
  float d = found.distance;
  const float t = found.t;
  const float endMode = std::floor((v.widths.z * 0.5F) + 0.25F);
  const float startMode = v.widths.z - (2.0F * endMode);
  const glm::vec2 t0 = safeNormalize(b1, safeNormalize(c1, {1.0F, 0.0F}));
  const glm::vec2 t1 = safeNormalize(c1 - b1, safeNormalize(c1, {1.0F, 0.0F}));
  float along = 0.0F;
  const float behind = -glm::dot(p, t0);
  if (t <= 0.0F && behind > 0.0F) {
    along = -behind;
    if (startMode > 0.5F) {
      d = std::abs(cross2(p, t0));
    }
  }
  const glm::vec2 fromEnd = p - c1;
  const float beyond = glm::dot(fromEnd, t1);
  if (t >= 1.0F && beyond > 0.0F) {
    along = beyond;
    if (endMode > 0.5F) {
      d = std::abs(cross2(fromEnd, t1));
    }
  }
  const float w = glm::mix(v.widths.x, v.widths.y, t);
  float coverage = bandCoverage(d, w, pixel);
  const glm::vec4 dash = v.dashes;
  const float period = dash.x + dash.y + dash.z + dash.w;
  if (period > 0.0F) {
    const glm::vec4 arc = v.arc;
    const float tt = t * t;
    const float ttt = tt * t;
    const float s = arc.x + ((ttt - (2.0F * tt) + t) * arc.y) + (((3.0F * tt) - (2.0F * ttt)) * arc.w) +
                    ((ttt - tt) * arc.z) + along;
    const float x = s - (period * std::floor(s / period));
    const float second = dash.x + dash.y;
    float outside = 1e30F;
    for (const float shift : {0.0F, -period, period}) {
      outside = std::min({outside, intervalDistance(x + shift, 0.0F, dash.x),
                          intervalDistance(x + shift, second, second + dash.z)});
    }
    const float cap = v.widths.w;
    if (cap > 0.5F && cap < 1.5F) {
      coverage = std::clamp(0.5F + ((w - glm::length(glm::vec2{std::max(outside, 0.0F), d})) / pixel), 0.0F, 1.0F);
    } else {
      coverage *= std::clamp(0.5F - ((outside - (cap > 1.5F ? w : 0.0F)) / pixel), 0.0F, 1.0F);
    }
  }
  coverage *= halfPlaneCoverage(v.startCut, p, pixel) * halfPlaneCoverage(v.endCut, p, pixel) *
              halfPlaneCoverage(v.startLimit, p, pixel) * halfPlaneCoverage(v.endLimit, p, pixel);
  return glm::mix(unpack(v.startAbgr), unpack(v.endAbgr), t) * coverage;
}

/// Whether the window point lies inside the quad (corners in order, convex).
inline bool insideQuad(const CurveVertex* quad, glm::vec2 point) {
  float sign = 0.0F;
  for (int i = 0; i < 4; ++i) {
    const glm::vec2 a{quad[i].x, quad[i].y};
    const glm::vec2 b{quad[(i + 1) % 4].x, quad[(i + 1) % 4].y};
    const float side = cross2(b - a, point - a);
    if (side * sign < 0.0F) {
      return false;
    }
    if (side != 0.0F) {
      sign = side;
    }
  }
  return true;
}

/// What the quad draws at a window point (premultiplied; zero outside the quad).
/// `pixelSize`: window units per framebuffer pixel (1 / content scale).
inline glm::vec4 quadColor(const CurveVertex* quad, glm::vec2 point, float pixelSize = 1.0F) {
  if (!insideQuad(quad, point)) {
    return glm::vec4{0.0F};
  }
  // The affine map window -> local from three corners.
  const glm::vec2 w0{quad[0].x, quad[0].y};
  const glm::mat2 window{glm::vec2{quad[1].x, quad[1].y} - w0, glm::vec2{quad[3].x, quad[3].y} - w0};
  const glm::mat2 local{quad[1].local - quad[0].local, quad[3].local - quad[0].local};
  const glm::mat2 toLocal = local * glm::inverse(window);
  const glm::vec2 p = quad[0].local + (toLocal * (point - w0));
  const float pixel = std::sqrt(std::abs(glm::determinant(toLocal))) * pixelSize;
  return pieceColor(quad[0], p, pixel);
}

/// Premultiplied RGBA image of every curve quad in a built draw list composited in order
/// (ONE, INV_SRC_ALPHA) over transparent, sampled at pixel centers.
struct Image {
  int width{};
  int height{};
  std::vector<glm::vec4> pixels;
  [[nodiscard]] glm::vec4 at(int x, int y) const { return pixels[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(x)]; }
};

inline Image render(const DrawList& list, int width, int height, float contentScale = 1.0F) {
  Image image{width, height, std::vector<glm::vec4>(static_cast<std::size_t>(width * height), glm::vec4{0.0F})};
  const auto vertices = list.curveVertices();
  for (std::size_t q = 0; q + 3 < vertices.size(); q += 4) {
    const CurveVertex* quad = &vertices[q];
    float lx = 1e30F;
    float ly = 1e30F;
    float hx = -1e30F;
    float hy = -1e30F;
    for (int i = 0; i < 4; ++i) {
      lx = std::min(lx, quad[i].x * contentScale);
      ly = std::min(ly, quad[i].y * contentScale);
      hx = std::max(hx, quad[i].x * contentScale);
      hy = std::max(hy, quad[i].y * contentScale);
    }
    for (int y = std::max(0, static_cast<int>(ly)); y < std::min(height, static_cast<int>(hy) + 1); ++y) {
      for (int x = std::max(0, static_cast<int>(lx)); x < std::min(width, static_cast<int>(hx) + 1); ++x) {
        const glm::vec2 point = (glm::vec2{static_cast<float>(x), static_cast<float>(y)} + 0.5F) / contentScale;
        const glm::vec4 src = quadColor(quad, point, 1.0F / contentScale);
        glm::vec4& dst = image.pixels[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(x)];
        dst = src + (dst * (1.0F - src.a));
      }
    }
  }
  return image;
}

}  // namespace plum::curve_reference
