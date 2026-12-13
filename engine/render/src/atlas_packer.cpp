#include "engine/render/atlas_packer.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace engine {

AtlasPacker::AtlasPacker(std::uint32_t width, std::uint32_t height, std::uint32_t cell)
    : width_(width), height_(height), cell_(cell) {
  if (cell == 0 || width == 0 || height == 0 || width % cell != 0 || height % cell != 0) {
    throw std::invalid_argument("AtlasPacker: size must be a positive multiple of cell");
  }
  skyline_.push_back({0, 0, width / cell});
}

std::optional<AtlasPacker::Rect> AtlasPacker::insert(std::uint32_t width, std::uint32_t height) {
  if (width == 0 || height == 0) {
    return std::nullopt;
  }
  const std::uint32_t w = (width + cell_ - 1) / cell_;
  const std::uint32_t h = (height + cell_ - 1) / cell_;
  const std::uint32_t columns = width_ / cell_;
  const std::uint32_t rows = height_ / cell_;

  // Try every segment start as the left edge; the rectangle rests on the highest segment
  // it spans. Keep the lowest top, then the leftmost.
  std::size_t bestIndex = 0;
  std::uint32_t bestY = std::numeric_limits<std::uint32_t>::max();
  std::uint32_t bestX = 0;
  for (std::size_t i = 0; i < skyline_.size(); ++i) {
    const std::uint32_t x = skyline_[i].x;
    if (x + w > columns) {
      break;
    }
    std::uint32_t y = 0;
    std::uint32_t covered = 0;
    for (std::size_t j = i; j < skyline_.size() && covered < w; ++j) {
      y = std::max(y, skyline_[j].y);
      covered += skyline_[j].width;
    }
    if (y + h <= rows && y < bestY) {
      bestY = y;
      bestX = x;
      bestIndex = i;
    }
  }
  if (bestY == std::numeric_limits<std::uint32_t>::max()) {
    return std::nullopt;
  }

  // Replace the covered part of the skyline with one segment at the new top.
  std::vector<Segment> next(skyline_.begin(), skyline_.begin() + static_cast<std::ptrdiff_t>(bestIndex));
  next.push_back({bestX, bestY + h, w});
  const std::uint32_t end = bestX + w;
  for (std::size_t j = bestIndex; j < skyline_.size(); ++j) {
    const Segment& s = skyline_[j];
    const std::uint32_t segmentEnd = s.x + s.width;
    if (segmentEnd <= end) {
      continue;  // fully covered
    }
    if (s.x < end) {
      next.push_back({end, s.y, segmentEnd - end});  // partly covered: keep the right part
    } else {
      next.push_back(s);
    }
  }
  // Merge neighbours at the same height.
  skyline_.clear();
  for (const Segment& s : next) {
    if (!skyline_.empty() && skyline_.back().y == s.y) {
      skyline_.back().width += s.width;
    } else {
      skyline_.push_back(s);
    }
  }

  usedCells_ += std::uint64_t{w} * h;
  return Rect{bestX * cell_, bestY * cell_, w * cell_, h * cell_};
}

double AtlasPacker::occupancy() const {
  const auto total = static_cast<double>(width_ / cell_) * static_cast<double>(height_ / cell_);
  return static_cast<double>(usedCells_) / total;
}

}  // namespace engine
