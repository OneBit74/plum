// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal to the widgets: where rows of different heights stand, as if all of them were made. Rows
// whose height is not known yet count as an estimate. A Fenwick tree: a new height, the place of
// a row and the row at a place cost O(log rows), another estimate O(1).

#include <cstddef>
#include <cstdint>
#include <vector>

namespace plum::detail {

class RowOffsets {
 public:
  /// The rows' heights in order; negative: not known.
  void assign(std::vector<float> heights);
  void setHeight(std::size_t slot, float height);
  /// What rows of unknown height count as.
  void setEstimate(float height) { estimate_ = height; }
  /// Between two rows.
  void setGap(float gap) { gap_ = gap; }

  [[nodiscard]] std::size_t size() const { return heights_.size(); }
  [[nodiscard]] float estimate() const { return estimate_; }
  [[nodiscard]] float gap() const { return gap_; }
  [[nodiscard]] bool known(std::size_t slot) const { return heights_[slot] >= 0.0F; }
  [[nodiscard]] std::size_t knownCount() const { return known_; }
  [[nodiscard]] float height(std::size_t slot) const { return known(slot) ? heights_[slot] : estimate_; }
  /// Together, of the rows whose height is known.
  [[nodiscard]] double knownHeight() const;

  /// Where a row begins; size(): where one after the last would.
  [[nodiscard]] double top(std::size_t slot) const;
  [[nodiscard]] double bottom(std::size_t slot) const { return top(slot) + static_cast<double>(height(slot)); }
  /// The row at `y`, or before the gap at `y`; before the first row 0, after the last one that.
  [[nodiscard]] std::size_t slotAt(double y) const;

 private:
  // Of a run of rows: the heights known, and how many are not.
  struct Run {
    double height{0.0};
    std::uint32_t unknown{0};
  };
  [[nodiscard]] double lengthOf(const Run& run, std::size_t rows) const {
    return run.height + (static_cast<double>(run.unknown) * static_cast<double>(estimate_)) +
           (static_cast<double>(rows) * static_cast<double>(gap_));
  }

  std::vector<float> heights_;
  std::vector<Run> runs_;  // runs_[i - 1]: the (i & -i) rows that end with row i - 1
  std::size_t known_{0};
  float estimate_{0.0F};
  float gap_{0.0F};
};

}  // namespace plum::detail
