// SPDX-License-Identifier: MPL-2.0
#include "atlas_packer.hpp"

#include <limits>
#include <stdexcept>
#include <tuple>

namespace plum {

AtlasPacker::AtlasPacker(std::uint32_t width, std::uint32_t height, std::uint32_t cell)
    : width_(width), height_(height), cell_(cell) {
  if (cell == 0 || width == 0 || height == 0 || width % cell != 0 || height % cell != 0) {
    throw std::invalid_argument("AtlasPacker: size must be a positive multiple of cell");
  }
  newNode(0, 0, width / cell, height / cell, kNone);
}

int AtlasPacker::newNode(std::uint32_t x, std::uint32_t y, std::uint32_t width,
                         std::uint32_t height, int parent) {
  const Node node{.x = x, .y = y, .width = width, .height = height, .parent = parent};
  if (!spare_.empty()) {
    const int index = spare_.back();
    spare_.pop_back();
    nodes_[static_cast<std::size_t>(index)] = node;
    return index;
  }
  nodes_.push_back(node);
  return static_cast<int>(nodes_.size() - 1);
}

void AtlasPacker::releaseNode(int index) {
  nodes_[static_cast<std::size_t>(index)].alive = false;
  spare_.push_back(index);
}

bool AtlasPacker::isFreeLeaf(int index) const {
  const Node& n = nodes_[static_cast<std::size_t>(index)];
  return n.alive && n.isLeaf() && !n.used;
}

void AtlasPacker::splitInto(int index, int a, int b) {
  nodes_[static_cast<std::size_t>(index)].first = a;
  nodes_[static_cast<std::size_t>(index)].second = b;
}

// Cuts free leaf `leaf` so that a w x h rectangle sits at its top-left corner and returns
// the used leaf. Of the two guillotine cuts, takes the one whose larger leftover piece is
// bigger, which keeps big free areas for later inserts.
int AtlasPacker::place(int leaf, std::uint32_t w, std::uint32_t h) {
  const Node n = nodes_[static_cast<std::size_t>(leaf)];
  const std::uint32_t right = n.width - w;
  const std::uint32_t below = n.height - h;
  if (right == 0 && below == 0) {
    nodes_[static_cast<std::size_t>(leaf)].used = true;
    return leaf;
  }

  // Cut across first (full-width strip of height h, then the rest below) or down first
  // (full-height strip of width w, then the rest to the right).
  const std::uint64_t acrossLargest =
      std::max(std::uint64_t{right} * h, std::uint64_t{n.width} * below);
  const std::uint64_t downLargest =
      std::max(std::uint64_t{right} * n.height, std::uint64_t{w} * below);
  const bool across = acrossLargest >= downLargest;

  if (across) {
    if (below == 0) {  // only a piece to the right is left
      const int used = newNode(n.x, n.y, w, h, leaf);
      const int rest = newNode(n.x + w, n.y, right, h, leaf);
      splitInto(leaf, used, rest);
      nodes_[static_cast<std::size_t>(used)].used = true;
      return used;
    }
    const int strip = newNode(n.x, n.y, n.width, h, leaf);
    const int rest = newNode(n.x, n.y + h, n.width, below, leaf);
    splitInto(leaf, strip, rest);
    return place(strip, w, h);
  }
  if (right == 0) {  // only a piece below is left
    const int used = newNode(n.x, n.y, w, h, leaf);
    const int rest = newNode(n.x, n.y + h, w, below, leaf);
    splitInto(leaf, used, rest);
    nodes_[static_cast<std::size_t>(used)].used = true;
    return used;
  }
  const int strip = newNode(n.x, n.y, w, n.height, leaf);
  const int rest = newNode(n.x + w, n.y, right, n.height, leaf);
  splitInto(leaf, strip, rest);
  return place(strip, w, h);
}

std::optional<AtlasPacker::Rect> AtlasPacker::insert(std::uint32_t width, std::uint32_t height) {
  if (width == 0 || height == 0) {
    return std::nullopt;
  }
  const std::uint32_t w = (width + cell_ - 1) / cell_;
  const std::uint32_t h = (height + cell_ - 1) / cell_;

  int best = kNone;
  std::tuple<std::uint64_t, std::uint32_t> bestScore{std::numeric_limits<std::uint64_t>::max(), 0};
  for (std::size_t i = 0; i < nodes_.size(); ++i) {
    const Node& n = nodes_[i];
    if (!isFreeLeaf(static_cast<int>(i)) || n.width < w || n.height < h) {
      continue;
    }
    // Least leftover area, then the smaller leftover side.
    const std::tuple<std::uint64_t, std::uint32_t> score{
        (std::uint64_t{n.width} * n.height) - (std::uint64_t{w} * h),
        std::min(n.width - w, n.height - h)};
    if (score < bestScore) {
      bestScore = score;
      best = static_cast<int>(i);
    }
  }
  if (best == kNone) {
    return std::nullopt;
  }

  const int used = place(best, w, h);
  usedCells_ += std::uint64_t{w} * h;
  const Node& n = nodes_[static_cast<std::size_t>(used)];
  return Rect{n.x * cell_, n.y * cell_, n.width * cell_, n.height * cell_};
}

bool AtlasPacker::remove(const Rect& rect) {
  if (rect.x % cell_ != 0 || rect.y % cell_ != 0 || rect.width % cell_ != 0 ||
      rect.height % cell_ != 0) {
    return false;
  }
  const Rect cells{rect.x / cell_, rect.y / cell_, rect.width / cell_, rect.height / cell_};
  int leaf = kNone;
  for (std::size_t i = 0; i < nodes_.size(); ++i) {
    const Node& n = nodes_[i];
    if (n.alive && n.isLeaf() && n.used && n.x == cells.x && n.y == cells.y &&
        n.width == cells.width && n.height == cells.height) {
      leaf = static_cast<int>(i);
      break;
    }
  }
  if (leaf == kNone) {
    return false;
  }

  nodes_[static_cast<std::size_t>(leaf)].used = false;
  usedCells_ -= std::uint64_t{cells.width} * cells.height;
  // Merge upwards: a node whose two children are both free leaves becomes a free leaf.
  int parent = nodes_[static_cast<std::size_t>(leaf)].parent;
  while (parent != kNone) {
    Node& p = nodes_[static_cast<std::size_t>(parent)];
    if (!isFreeLeaf(p.first) || !isFreeLeaf(p.second)) {
      break;
    }
    releaseNode(p.first);
    releaseNode(p.second);
    p.first = kNone;
    p.second = kNone;
    parent = p.parent;
  }
  return true;
}

double AtlasPacker::occupancy() const {
  const auto columns = width_ / cell_;  // whole cells
  const auto rows = height_ / cell_;
  const auto total = static_cast<double>(columns) * static_cast<double>(rows);
  return static_cast<double>(usedCells_) / total;
}

std::size_t AtlasPacker::freeRectCount() const {
  std::size_t count = 0;
  for (std::size_t i = 0; i < nodes_.size(); ++i) {
    count += isFreeLeaf(static_cast<int>(i)) ? 1 : 0;
  }
  return count;
}

}  // namespace plum
