#include "engine/render/path_chain.hpp"

#include <algorithm>
#include <cmath>

namespace engine {
namespace {

glm::vec2 normalizeOr(glm::vec2 v, glm::vec2 fallback) {
  const float length = glm::length(v);
  return length > 1e-12F ? v / length : fallback;
}

glm::vec2 tangentAt(const QuadCurve& q, float t) {
  return normalizeOr(quadraticDerivative(q, t), normalizeOr(q.p2 - q.p0, {1.0F, 0.0F}));
}

// The image's "up" (its y = 0 edge) for a direction of travel: the left side on screen.
glm::vec2 upOf(glm::vec2 tangent) { return {tangent.y, -tangent.x}; }

float positiveModulo(float value, float period) {
  const float result = std::fmod(value, period);
  return result < 0.0F ? result + period : result;
}

}  // namespace

std::vector<PathPlacement> placeAlongPath(const Path& path, const AlongPath& along) {
  std::vector<PathPlacement> result;
  const std::vector<FlatSubpath> flat = flattenPath(path, 0.01F);
  for (std::size_t si = 0; si < flat.size(); ++si) {
    const FlatSubpath& subpath = flat[si];
    const float length = subpath.length;
    if (length <= 0.0F) {
      continue;
    }
    float spacing = std::max(along.spacing, 1e-3F);
    std::int32_t count = 0;
    if (subpath.closed && along.fitClosed) {
      count = std::max(1, static_cast<std::int32_t>(std::lround(length / spacing)));
      spacing = length / static_cast<float>(count);
    }
    // The first item at or after the start, and its index relative to the one at `offset`.
    const float first = positiveModulo(along.offset, spacing);
    const auto firstIndex = static_cast<std::int32_t>(std::lround((first - along.offset) / spacing));
    const float end = subpath.closed ? length - (spacing * 0.5F) : length + 1e-3F;
    for (std::int32_t k = 0;; ++k) {
      const float distance = first + (spacing * static_cast<float>(k));
      if (subpath.closed ? (count > 0 ? k >= count : distance > end) : distance > end) {
        break;
      }
      PathPlacement item{.distance = distance, .subpath = static_cast<std::uint32_t>(si), .index = firstIndex + k};
      if (along.chord) {
        if (!subpath.closed && distance + spacing > length + 1e-3F) {
          break;
        }
        const glm::vec2 a = samplePath(subpath, distance).position;
        const PathSample b = samplePath(subpath, distance + spacing);
        item.position = (a + b.position) * 0.5F;
        item.direction = normalizeOr(b.position - a, b.tangent);
      } else {
        const PathSample at = samplePath(subpath, distance);
        item.position = at.position;
        item.direction = at.tangent;
      }
      item.rotation = std::atan2(item.direction.y, item.direction.x);
      result.push_back(item);
    }
  }
  return result;
}

std::vector<StripQuad> imageStripQuads(const Path& path, float width, float repeat, float offset, float step) {
  std::vector<StripQuad> quads;
  const float half = width * 0.5F;
  if (!(half > 0.0F)) {
    return quads;
  }
  step = std::max(step, 0.5F);
  for (const FlatSubpath& subpath : flattenPath(path, step * 0.01F)) {
    if (subpath.length <= 0.0F) {
      continue;
    }
    const float tile = repeat > 0.0F ? repeat : subpath.length;
    const float shift = repeat > 0.0F ? offset : 0.0F;

    // Samples: distance, point and the (possibly mitered) up vector.
    struct Sample {
      float distance;
      glm::vec2 point;
      glm::vec2 up;
    };
    std::vector<Sample> samples;
    const std::size_t count = subpath.pieces.size();
    for (std::size_t i = 0; i < count; ++i) {
      const PathPiece& piece = subpath.pieces[i];
      const float turn = std::acos(std::clamp(glm::dot(tangentAt(piece.curve, 0.0F), tangentAt(piece.curve, 1.0F)), -1.0F, 1.0F));
      const int parts = std::max({1, static_cast<int>(std::ceil(piece.length / step)), static_cast<int>(std::ceil(turn / 0.15F))});
      std::vector<float> at;
      for (int j = 0; j < parts; ++j) {
        at.push_back(piece.length * static_cast<float>(j) / static_cast<float>(parts));
      }
      // Where a copy of the image ends inside the piece.
      for (float boundary = shift + (std::ceil((piece.start - shift) / tile) * tile); boundary < piece.start + piece.length;
           boundary += tile) {
        if (boundary > piece.start) {
          at.push_back(boundary - piece.start);
        }
      }
      std::ranges::sort(at);
      for (std::size_t j = 0; j < at.size(); ++j) {
        if (j > 0 && at[j] - at[j - 1] < 1e-4F) {
          continue;
        }
        const float t = quadraticParameterAt(piece.curve, at[j]);
        glm::vec2 up = upOf(tangentAt(piece.curve, t));
        if (j == 0 && piece.corner && (i > 0 || subpath.closed)) {
          // A corner: the miter of both sides keeps the strip closed and the width even.
          const glm::vec2 before = upOf(tangentAt(subpath.pieces[(i + count - 1) % count].curve, 1.0F));
          const glm::vec2 miter = normalizeOr(before + up, up);
          up = miter / std::max(glm::dot(miter, up), 0.25F);
        }
        samples.push_back({piece.start + at[j], quadraticPoint(piece.curve, t), up});
      }
    }
    // The end: the start again on closed subpaths.
    if (subpath.closed) {
      samples.push_back({subpath.length, samples.front().point, samples.front().up});
    } else {
      const QuadCurve& last = subpath.pieces.back().curve;
      samples.push_back({subpath.length, last.p2, upOf(tangentAt(last, 1.0F))});
    }

    for (std::size_t j = 0; j + 1 < samples.size(); ++j) {
      const Sample& a = samples[j];
      const Sample& b = samples[j + 1];
      const float copy = std::floor((((a.distance + b.distance) * 0.5F) - shift) / tile);
      const float ua = std::clamp(((a.distance - shift) / tile) - copy, 0.0F, 1.0F);
      const float ub = std::clamp(((b.distance - shift) / tile) - copy, 0.0F, 1.0F);
      quads.push_back({.corners = {a.point + (a.up * half), b.point + (b.up * half), b.point - (b.up * half),
                                   a.point - (a.up * half)},
                       .uv = {glm::vec2{ua, 0.0F}, glm::vec2{ub, 0.0F}, glm::vec2{ub, 1.0F}, glm::vec2{ua, 1.0F}}});
    }
  }
  return quads;
}

}  // namespace engine
