// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace plum {

/// Places rectangles in a fixed-size area and frees them again (guillotine packing). Every
/// position and size is a multiple of `cell`, which is what keeps atlas mip levels from
/// mixing neighbours. Pure CPU code.
///
/// Each insert cuts a free rectangle into the placed one plus up to two leftover pieces,
/// recorded as a binary tree. Removing marks the leaf free and merges siblings upwards, so
/// freeing everything restores one free rectangle covering the whole area.
class AtlasPacker {
 public:
  struct Rect {
    std::uint32_t x{};
    std::uint32_t y{};
    std::uint32_t width{};
    std::uint32_t height{};

    friend bool operator==(const Rect&, const Rect&) = default;
  };

  /// width and height must be multiples of cell.
  AtlasPacker(std::uint32_t width, std::uint32_t height, std::uint32_t cell);

  /// Reserves a width x height area (rounded up to whole cells); nullopt when it does not
  /// fit. Picks the free rectangle with the least area left over (best area fit).
  std::optional<Rect> insert(std::uint32_t width, std::uint32_t height);

  /// Frees a rectangle returned by insert(). Returns false if it is not currently placed.
  bool remove(const Rect& rect);

  [[nodiscard]] std::uint32_t width() const { return width_; }
  [[nodiscard]] std::uint32_t height() const { return height_; }
  /// Fraction of the area covered by placed rectangles (after rounding to cells).
  [[nodiscard]] double occupancy() const;
  /// Number of free rectangles (fragmentation indicator; 1 when empty).
  [[nodiscard]] std::size_t freeRectCount() const;

 private:
  static constexpr int kNone = -1;

  // A tree node in cells. Leaves are free or used; inner nodes have exactly two children.
  struct Node {
    std::uint32_t x{}, y{}, width{}, height{};
    int parent{kNone};
    int first{kNone};  // children are `first` and `second` for inner nodes
    int second{kNone};
    bool used{false};
    bool alive{true};

    [[nodiscard]] bool isLeaf() const { return first == kNone; }
  };

  int newNode(std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height,
              int parent);
  void releaseNode(int index);
  void splitInto(int index, int a, int b);
  int place(int leaf, std::uint32_t w, std::uint32_t h);
  [[nodiscard]] bool isFreeLeaf(int index) const;

  std::uint32_t width_;
  std::uint32_t height_;
  std::uint32_t cell_;
  std::vector<Node> nodes_;  // nodes_[0] is the root
  std::vector<int> spare_;   // released node slots for reuse
  std::uint64_t usedCells_{0};
};

}  // namespace plum
