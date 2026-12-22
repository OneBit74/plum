// SPDX-License-Identifier: MPL-2.0
#include "plum/render/damage.hpp"

#include "plum/core/profiling.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <vector>

namespace plum {
namespace {

bool contains(const ClipRect& outer, const ClipRect& inner) {
  return inner.min.x >= outer.min.x && inner.min.y >= outer.min.y && inner.max.x <= outer.max.x &&
         inner.max.y <= outer.max.y;
}

// An unchanged opaque quad, with its place in both frames' drawing order.
struct Occluder {
  std::size_t previous;
  std::size_t current;
  ClipRect area;
};

float areaOf(const ClipRect& r) { return std::max(r.max.x - r.min.x, 0.0F) * std::max(r.max.y - r.min.y, 0.0F); }

ClipRect unite(const ClipRect& a, const ClipRect& b) { return {glm::min(a.min, b.min), glm::max(a.max, b.max)}; }

bool touch(const ClipRect& a, const ClipRect& b) {
  return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y;
}

// Merges rectangles: those that overlap or touch (redrawn areas must be disjoint: each is
// cleared and drawn on its own), and those whose union adds little area (fewer passes),
// until at most `maxRects` are left (then the cheapest unions).
void mergeRects(std::vector<ClipRect>& rects, std::size_t maxRects) {
  PLUM_ZONE_SCOPED;
  // Many tiny rectangles (a grid of changing dots): first one per 64-pixel cell.
  if (rects.size() > 64) {
    std::unordered_map<std::uint64_t, ClipRect> cells;
    for (const ClipRect& r : rects) {
      const glm::ivec2 cell = glm::ivec2{glm::floor(((r.min + r.max) * 0.5F) / 64.0F)};
      const std::uint64_t key = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cell.x)) << 32U) |
                                static_cast<std::uint32_t>(cell.y);
      const auto [it, inserted] = cells.try_emplace(key, r);
      if (!inserted) {
        it->second = unite(it->second, r);
      }
    }
    rects.clear();
    for (const auto& [key, r] : cells) {
      rects.push_back(r);
    }
  }
  constexpr float kCheapUnion = 32.0F * 32.0F;  // extra area worth one pass less
  for (bool merged = true; merged;) {
    merged = false;
    for (std::size_t i = 0; i < rects.size() && !merged; ++i) {
      for (std::size_t j = i + 1; j < rects.size() && !merged; ++j) {
        const ClipRect u = unite(rects[i], rects[j]);
        if (touch(rects[i], rects[j]) || areaOf(u) <= areaOf(rects[i]) + areaOf(rects[j]) + kCheapUnion) {
          rects[i] = u;
          rects.erase(rects.begin() + static_cast<std::ptrdiff_t>(j));
          merged = true;
        }
      }
    }
    if (!merged && rects.size() > maxRects) {
      // Too many passes: unite the pair that adds the least area.
      std::size_t bestI = 0;
      std::size_t bestJ = 1;
      float best = std::numeric_limits<float>::infinity();
      for (std::size_t i = 0; i < rects.size(); ++i) {
        for (std::size_t j = i + 1; j < rects.size(); ++j) {
          const float cost = areaOf(unite(rects[i], rects[j])) - areaOf(rects[i]) - areaOf(rects[j]);
          if (cost < best) {
            best = cost;
            bestI = i;
            bestJ = j;
          }
        }
      }
      rects[bestI] = unite(rects[bestI], rects[bestJ]);
      rects.erase(rects.begin() + static_cast<std::ptrdiff_t>(bestJ));
      merged = true;  // a union can touch others: check again
    }
  }
}

}  // namespace

Damage computeDamage(std::span<const QuadFootprint> previous, std::span<const QuadFootprint> current,
                     glm::vec2 viewport, float margin, float fullFraction, std::size_t maxRects) {
  PLUM_ZONE_SCOPED;
  // Match quads by hash, in order: the k-th quad with a hash in one frame pairs with the
  // k-th with that hash in the other.
  std::unordered_map<std::uint64_t, std::vector<std::size_t>> waiting;  // previous quads by hash
  waiting.reserve(previous.size());
  for (std::size_t i = previous.size(); i-- > 0;) {
    waiting[previous[i].hash].push_back(i);  // reversed: back() is the earliest
  }
  std::vector<std::ptrdiff_t> previousOf(current.size(), -1);
  std::vector<bool> previousMatched(previous.size(), false);
  for (std::size_t i = 0; i < current.size(); ++i) {
    const auto found = waiting.find(current[i].hash);
    if (found != waiting.end() && !found->second.empty()) {
      previousOf[i] = static_cast<std::ptrdiff_t>(found->second.back());
      previousMatched[found->second.back()] = true;
      found->second.pop_back();
    }
  }

  std::vector<Occluder> occluders;
  for (std::size_t i = 0; i < current.size(); ++i) {
    if (previousOf[i] >= 0 && current[i].opaque) {
      occluders.push_back({static_cast<std::size_t>(previousOf[i]), i, *current[i].opaque});
    }
  }
  // Whether an unchanged opaque quad drawn after position `index` (of the frame the damage
  // comes from) covers `area`.
  const auto covered = [&](const ClipRect& area, std::size_t index, bool inCurrent) {
    return std::ranges::any_of(occluders, [&](const Occluder& o) {
      return (inCurrent ? o.current : o.previous) > index && contains(o.area, area);
    });
  };

  std::vector<ClipRect> rects;
  const ClipRect screen{glm::vec2{0.0F}, viewport};
  const auto add = [&](const ClipRect& bounds) {
    const ClipRect area = intersect({bounds.min - glm::vec2{margin}, bounds.max + glm::vec2{margin}}, screen);
    if (!area.empty()) {
      rects.push_back(area);
    }
  };
  for (std::size_t i = 0; i < current.size(); ++i) {
    if (previousOf[i] < 0 && !covered(current[i].bounds, i, true)) {
      add(current[i].bounds);  // new or changed: draw it
    }
  }
  for (std::size_t i = 0; i < previous.size(); ++i) {
    if (!previousMatched[i] && !covered(previous[i].bounds, i, false)) {
      add(previous[i].bounds);  // gone or changed: draw what is there now
    }
  }
  if (rects.empty()) {
    return {};
  }
  mergeRects(rects, maxRects);
  float area = 0.0F;
  for (const ClipRect& r : rects) {
    area += areaOf(r);
  }
  if (area > fullFraction * viewport.x * viewport.y) {
    return {.full = true, .rects = {}};
  }
  return {.full = false, .rects = std::move(rects)};
}

}  // namespace plum
