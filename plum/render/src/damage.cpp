// SPDX-License-Identifier: MPL-2.0
#include "damage.hpp"

#include "plum/core/profiling.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <span>
#include <unordered_map>
#include <utility>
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

// Finds an occluder that covers an area. One that does covers its top left corner too, so a grid
// over the window tells which ones to ask: those that reach that corner's cell. What lies outside
// of the window counts for the cells at its edge, for areas and occluders alike. The few that
// reach over much of the window are asked first and are in no cell.
class Occluders {
 public:
  // `questions`: how many areas will be asked about; for few, a grid costs more than it saves.
  Occluders(std::vector<Occluder> all, glm::vec2 viewport, std::size_t questions) : all_(std::move(all)) {
    constexpr std::size_t kPlainScan = 65536;  // comparisons, at a nanosecond or so each
    if (all_.size() * questions <= kPlainScan) {
      return;
    }
    scale_ = static_cast<float>(kCells) / glm::max(viewport, glm::vec2{1.0F});
    const auto split = std::ranges::partition(all_, [this](const Occluder& o) {
      const glm::ivec2 cells = cellOf(o.area.max) - cellOf(o.area.min) + 1;
      return cells.x * cells.y <= kLargeCells;
    });
    large_.assign(split.begin(), split.end());
    all_.erase(split.begin(), split.end());
    // Counted, then placed: one array for all cells.
    first_.assign((kCells * kCells) + 1, 0);
    eachCell([this](std::size_t cell, std::uint32_t) { ++first_[cell + 1]; });
    std::partial_sum(first_.begin(), first_.end(), first_.begin());
    inCells_.resize(first_.back());
    std::vector<std::uint32_t> next(first_.begin(), first_.end() - 1);
    eachCell([&](std::size_t cell, std::uint32_t occluder) { inCells_[next[cell]++] = occluder; });
  }

  // Whether one drawn after position `index` (of the frame the area comes from) covers `area`.
  [[nodiscard]] bool cover(const ClipRect& area, std::size_t index, bool inCurrent) const {
    const auto covers = [&](const Occluder& o) {
      return (inCurrent ? o.current : o.previous) > index && contains(o.area, area);
    };
    if (first_.empty()) {
      return std::ranges::any_of(all_, covers);
    }
    if (std::ranges::any_of(large_, covers)) {
      return true;
    }
    const glm::ivec2 cell = cellOf(area.min);
    const std::size_t at = (static_cast<std::size_t>(cell.y) * kCells) + static_cast<std::size_t>(cell.x);
    const std::span<const std::uint32_t> here = std::span{inCells_}.subspan(first_[at], first_[at + 1] - first_[at]);
    return std::ranges::any_of(here, [&](std::uint32_t occluder) { return covers(all_[occluder]); });
  }

 private:
  static constexpr std::size_t kCells = 16;  // in each direction
  static constexpr int kLargeCells = 64;     // of 256: more are large

  [[nodiscard]] glm::ivec2 cellOf(glm::vec2 point) const {
    // fmin and fmax: a coordinate that is not a number (it covers nothing) gets some cell too.
    const auto clamped = [](float v) { return static_cast<int>(std::fmin(std::fmax(v, 0.0F), static_cast<float>(kCells - 1))); };
    return {clamped(point.x * scale_.x), clamped(point.y * scale_.y)};
  }

  template <typename Visit>
  void eachCell(const Visit& visit) const {
    for (std::uint32_t i = 0; i < all_.size(); ++i) {
      const glm::ivec2 low = cellOf(all_[i].area.min);
      const glm::ivec2 high = cellOf(all_[i].area.max);
      for (int y = low.y; y <= high.y; ++y) {
        for (int x = low.x; x <= high.x; ++x) {
          visit((static_cast<std::size_t>(y) * kCells) + static_cast<std::size_t>(x), i);
        }
      }
    }
  }

  std::vector<Occluder> all_;    // with a grid: without the large ones
  std::vector<Occluder> large_;  // only with a grid
  glm::vec2 scale_{0.0F};
  std::vector<std::uint32_t> first_;  // where each cell starts in inCells_; empty: no grid
  std::vector<std::uint32_t> inCells_;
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
  const auto matched = static_cast<std::size_t>(std::ranges::count(previousMatched, true));
  const Occluders covering{std::move(occluders), viewport, (current.size() - matched) + (previous.size() - matched)};

  std::vector<ClipRect> rects;
  const ClipRect screen{glm::vec2{0.0F}, viewport};
  const auto add = [&](const ClipRect& bounds) {
    const ClipRect area = intersect({bounds.min - glm::vec2{margin}, bounds.max + glm::vec2{margin}}, screen);
    if (!area.empty()) {
      rects.push_back(area);
    }
  };
  for (std::size_t i = 0; i < current.size(); ++i) {
    if (previousOf[i] < 0 && !covering.cover(current[i].bounds, i, true)) {
      add(current[i].bounds);  // new or changed: draw it
    }
  }
  for (std::size_t i = 0; i < previous.size(); ++i) {
    if (!previousMatched[i] && !covering.cover(previous[i].bounds, i, false)) {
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
