#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace engine {

/// Places rectangles in a fixed-size area (skyline, bottom-left heuristic). Every position
/// and size is a multiple of `cell`, which is what keeps atlas mip levels from mixing
/// neighbours. Pure CPU code.
class AtlasPacker {
 public:
  struct Rect {
    std::uint32_t x{};
    std::uint32_t y{};
    std::uint32_t width{};
    std::uint32_t height{};
  };

  /// width and height must be multiples of cell.
  AtlasPacker(std::uint32_t width, std::uint32_t height, std::uint32_t cell);

  /// Reserves a width x height area (rounded up to whole cells); nullopt when it does not fit.
  std::optional<Rect> insert(std::uint32_t width, std::uint32_t height);

  [[nodiscard]] std::uint32_t width() const { return width_; }
  [[nodiscard]] std::uint32_t height() const { return height_; }
  /// Fraction of the area covered by inserted rectangles (after rounding to cells).
  [[nodiscard]] double occupancy() const;

 private:
  // Skyline segment in cells: [x, x + width) is filled up to y.
  struct Segment {
    std::uint32_t x;
    std::uint32_t y;
    std::uint32_t width;
  };

  std::uint32_t width_;
  std::uint32_t height_;
  std::uint32_t cell_;
  std::vector<Segment> skyline_;
  std::uint64_t usedCells_{0};
};

}  // namespace engine
