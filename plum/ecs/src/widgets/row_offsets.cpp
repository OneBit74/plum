// SPDX-License-Identifier: MPL-2.0
#include "row_offsets.hpp"

#include <algorithm>
#include <bit>
#include <utility>

namespace plum::detail {

void RowOffsets::assign(std::vector<float> heights) {
  heights_ = std::move(heights);
  runs_.assign(heights_.size(), Run{});
  known_ = 0;
  for (std::size_t i = 1; i <= heights_.size(); ++i) {
    Run& run = runs_[i - 1];
    if (known(i - 1)) {
      run.height += static_cast<double>(heights_[i - 1]);
      ++known_;
    } else {
      ++run.unknown;
    }
    if (const std::size_t around = i + (i & (~i + 1)); around <= heights_.size()) {
      runs_[around - 1].height += run.height;
      runs_[around - 1].unknown += run.unknown;
    }
  }
}

void RowOffsets::setHeight(std::size_t slot, float height) {
  const bool first = !known(slot);
  const double change = static_cast<double>(height) - (first ? 0.0 : static_cast<double>(heights_[slot]));
  heights_[slot] = height;
  known_ += first ? 1U : 0U;
  for (std::size_t i = slot + 1; i <= heights_.size(); i += i & (~i + 1)) {
    runs_[i - 1].height += change;
    runs_[i - 1].unknown -= first ? 1U : 0U;
  }
}

double RowOffsets::knownHeight() const {
  double sum = 0.0;
  for (std::size_t i = heights_.size(); i > 0; i &= i - 1) {
    sum += runs_[i - 1].height;
  }
  return sum;
}

double RowOffsets::top(std::size_t slot) const {
  double sum = 0.0;
  for (std::size_t i = std::min(slot, heights_.size()); i > 0; i &= i - 1) {
    sum += lengthOf(runs_[i - 1], i & (~i + 1));
  }
  return sum;
}

std::size_t RowOffsets::slotAt(double y) const {
  if (heights_.empty()) {
    return 0;
  }
  // The rows that end, with the gap after them, at or before `y`: half of what is left at a time.
  std::size_t before = 0;
  double left = y;
  for (std::size_t rows = std::bit_floor(heights_.size()); rows > 0; rows /= 2) {
    if (before + rows > heights_.size()) {
      continue;
    }
    if (const double length = lengthOf(runs_[before + rows - 1], rows); length <= left) {
      before += rows;
      left -= length;
    }
  }
  return std::min(before, heights_.size() - 1);
}

}  // namespace plum::detail
