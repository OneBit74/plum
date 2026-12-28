// SPDX-License-Identifier: MPL-2.0
#include "table_columns.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace plum::detail {

float userColumnWidth(std::span<const float> byUser, std::size_t column) {
  const float width = column < byUser.size() ? byUser[column] : 0.0F;
  return std::isfinite(width) ? std::max(width, 0.0F) : 0.0F;
}

std::vector<int> shownColumns(std::size_t count, std::span<const int> order) {
  std::vector<int> shown;
  shown.reserve(count);
  std::vector<bool> listed(count);
  for (const int column : order) {
    if (column >= 0 && std::cmp_less(column, count) && !listed[static_cast<std::size_t>(column)]) {
      listed[static_cast<std::size_t>(column)] = true;
      shown.push_back(column);
    }
  }
  for (std::size_t c = 0; c < count; ++c) {
    if (!listed[c]) {
      shown.push_back(static_cast<int>(c));
    }
  }
  return shown;
}

std::vector<int> columnPlaces(std::span<const int> shown) {
  std::vector<int> places(shown.size());
  for (std::size_t place = 0; place < shown.size(); ++place) {
    places[static_cast<std::size_t>(shown[place])] = static_cast<int>(place);
  }
  return places;
}

FrozenColumns frozenColumns(std::span<const int> shown, std::span<const float> widths, int wanted, float room) {
  constexpr float kLeftToScroll = 80.0F;  // or half of a narrower table
  const float most = room - std::min(kLeftToScroll, room * 0.5F);
  FrozenColumns frozen;
  for (const int column : shown) {
    const float width = widths[static_cast<std::size_t>(column)];
    if (frozen.count >= wanted || frozen.width + width > most) {
      break;
    }
    ++frozen.count;
    frozen.width += width;
  }
  return frozen;
}

std::vector<float> tableColumnWidths(std::span<const TableColumn> columns, std::span<const float> byUser, float room,
                                     std::span<const float> own) {
  std::vector<float> widths(columns.size());
  std::vector<std::size_t> growing;
  float left = room;
  float weights = 0.0F;
  for (std::size_t c = 0; c < columns.size(); ++c) {
    const SizeRule rule = columns[c].width;
    const float user = userColumnWidth(byUser, c);
    const float given = user > 0.0F ? user : userColumnWidth(own, c);
    if (given <= 0.0F && rule.kind == SizeRule::Kind::Grow && rule.value > 0.0F) {
      growing.push_back(c);
      weights += rule.value;
      continue;
    }
    const float byRule = rule.kind == SizeRule::Kind::Fixed     ? rule.value
                         : rule.kind == SizeRule::Kind::Percent ? std::floor(rule.value * 0.01F * room)
                                                                : 0.0F;
    widths[c] = std::max(given > 0.0F ? given : byRule, columns[c].minWidth);
    left -= widths[c];
  }
  // Those whose share is below their minimum get that; the others share again.
  for (bool shared = false; !shared;) {
    shared = true;
    for (const std::size_t c : growing) {
      if (const float minimum = columns[c].minWidth; left * columns[c].width.value / weights < minimum) {
        widths[c] = minimum;
        left -= minimum;
        weights -= columns[c].width.value;
        std::erase(growing, c);
        shared = false;
        break;
      }
    }
  }
  // Whole pixels that add up to what is left (rounded down: a table that fits must not scroll).
  left = std::floor(left);
  float before = 0.0F;
  float edge = 0.0F;
  for (const std::size_t c : growing) {
    before += columns[c].width.value;
    const float next = c == growing.back() ? left : std::round(left * before / weights);
    widths[c] = std::max(next - edge, columns[c].minWidth);
    edge = next;
  }
  return widths;
}

}  // namespace plum::detail
