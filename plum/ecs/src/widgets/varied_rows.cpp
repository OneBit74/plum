// SPDX-License-Identifier: MPL-2.0
#include "varied_rows.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "plum/ecs/layout.hpp"
#include "plum/ecs/scroll.hpp"
#include "../layout_transition.hpp"

namespace plum::detail {
namespace {

constexpr float kFarDown = 1.0e9F;  // the next layout makes it the end
constexpr std::size_t kKeptForGone = 1000;  // heights of items no longer in the list, at least

float sane(float height) { return height > 0.0F && std::isfinite(height) ? height : 0.0F; }

bool atEnd(const ScrollState& state, float offset) { return offset > 0.0F && offset >= state.maxOffset().y - 0.5F; }

}  // namespace

RowsPlace placeOfRows(flecs::entity container, flecs::entity firstChild) {
  RowsPlace place{.container = container, .scroller = rowScroller(container)};
  if (place.scroller.is_valid() && firstChild.is_valid()) {
    place.span = viewedSpan(firstChild);
  }
  return place;
}

void VariedRows::begin(const RowsPlace& place) {
  if (place.scroller.is_valid()) {
    const ScrollState& state = place.scroller.get<ScrollState>();
    offsetEnds_ = atEnd(state, state.offset.y);
    targetEnds_ = atEnd(state, state.destination().y);
  }
}

void VariedRows::setItems(const ItemKeys& keys, std::vector<float> heights) {
  pinned_.reset();
  if (given_) {
    heights.resize(keys.size(), 0.0F);
    std::ranges::transform(heights, heights.begin(), sane);
    offsets_.assign(std::move(heights));
    return;
  }
  if (measured_.size() > (2 * keys.size()) + kKeptForGone) {
    std::erase_if(measured_, [&](const auto& row) { return !keys.find(row.first); });
  }
  heights.assign(keys.size(), -1.0F);
  for (const auto& [id, height] : measured_) {
    if (const std::optional<std::size_t> slot = keys.find(id)) {
      heights[*slot] = height;
    }
  }
  offsets_.assign(std::move(heights));
}

bool VariedRows::give(RowsPlace& place, std::vector<float> heights) {
  heights.resize(offsets_.size(), 0.0F);
  std::ranges::transform(heights, heights.begin(), sane);
  std::vector<std::size_t> changed;
  for (std::size_t slot = 0; slot < heights.size(); ++slot) {
    if (heights[slot] != offsets_.height(slot)) {
      changed.push_back(slot);
    }
  }
  if (changed.empty()) {
    return false;
  }
  keepingPlace(place, Heights::Corrected, [&] {
    if (changed.size() > heights.size() / 16) {
      offsets_.assign(std::move(heights));
      return;
    }
    for (const std::size_t slot : changed) {
      offsets_.setHeight(slot, heights[slot]);
    }
  });
  return true;
}

bool VariedRows::measure(RowsPlace& place, std::span<const MeasuredRow> rows, float estimate) {
  if (rows.empty()) {
    settling_ = false;
    return false;
  }
  const bool anew = std::exchange(stale_, false);
  std::vector<MeasuredRow> changed;
  Heights what = anew ? Heights::Anew : Heights::Corrected;
  for (const MeasuredRow& row : rows) {
    if (anew || !offsets_.known(row.slot) || offsets_.height(row.slot) != row.height) {
      if (!anew && !offsets_.known(row.slot)) {
        what = Heights::Found;
      }
      changed.push_back(row);
    }
  }
  const bool givenEstimate = estimate > 0.0F;
  settling_ = !changed.empty();
  if (changed.empty() && (!givenEstimate || estimate == offsets_.estimate())) {
    pinned_.reset();
    return false;
  }
  const float before = offsets_.estimate();
  keepingPlace(place, what, [&] {
    if (anew) {
      measured_.clear();
      offsets_.assign(std::vector<float>(offsets_.size(), -1.0F));
    }
    for (const MeasuredRow& row : changed) {
      offsets_.setHeight(row.slot, row.height);
      measured_.insert_or_assign(row.id, row.height);
    }
    if (givenEstimate) {
      offsets_.setEstimate(estimate);
    } else if (offsets_.knownCount() <= rows.size()) {
      // Of the first rows only: another average with each row would move the scrollbar all the
      // time. In whole pixels, which add up exactly.
      const double average = offsets_.knownHeight() / static_cast<double>(offsets_.knownCount());
      offsets_.setEstimate(std::max(static_cast<float>(std::round(average)), 1.0F));
    }
  });
  return anew || offsets_.estimate() != before;
}

// What is known already was in view before: that stays, and rows that came in above it grow
// upwards. In a view that shows only new ones it is the first one that begins in it.
std::size_t VariedRows::anchorSlot(double top, double height) const {
  if (pinned_) {
    return *pinned_;
  }
  if (top <= 0.0 || offsets_.size() == 0) {
    return 0;
  }
  if (top >= offsets_.top(offsets_.size())) {
    return offsets_.size();  // what comes after the rows
  }
  const std::size_t first = offsets_.slotAt(top);
  std::optional<std::size_t> begins;
  for (std::size_t slot = first; slot < offsets_.size(); ++slot) {
    const double at = offsets_.top(slot);
    if (at >= top + height) {
      break;
    }
    if (offsets_.known(slot)) {
      return slot;
    }
    if (!begins && at >= top) {
      begins = slot;
    }
  }
  return begins.value_or(first);
}

VariedRows::Anchor VariedRows::anchorOf(const RowsPlace& place, float offset, const Seen& seen) const {
  const ScrollState& state = place.scroller.get<ScrollState>();
  // Rows lower than expected make the content shorter, and layout then takes the offset back:
  // what counts is where it was meant to be.
  const bool clamped = seen.offset > offset && atEnd(state, offset);
  Anchor anchor{.offset = clamped ? seen.offset : offset, .end = seen.end && (clamped || offset == seen.offset)};
  const double top = static_cast<double>(place.span->x) + static_cast<double>(anchor.offset - state.offset.y);
  anchor.slot = anchorSlot(top, static_cast<double>(place.span->y - place.span->x));
  anchor.top = offsets_.top(anchor.slot);
  if (anchor.slot < offsets_.size() && anchor.top < top) {
    anchor.out = top - anchor.top;
    anchor.height = static_cast<double>(offsets_.height(anchor.slot));
  }
  return anchor;
}

template <typename Change>
void VariedRows::keepingPlace(RowsPlace& place, Heights what, const Change& change) {
  if (!place.span) {
    change();
    return;
  }
  const ScrollState before = place.scroller.get<ScrollState>();
  const Anchor offset = anchorOf(place, before.offset.y, offset_);
  const Anchor target = before.animating ? anchorOf(place, before.target.y, target_) : offset;
  change();
  const auto moved = [&](const Anchor& anchor) {
    if (anchor.end && what != Heights::Corrected) {
      return kFarDown;
    }
    double by = offsets_.top(anchor.slot) - anchor.top;
    if (what == Heights::Anew && anchor.height > 0.0) {
      // The same part of the row stays out of the view, or a lower one could be out as a whole.
      by += anchor.out * ((static_cast<double>(offsets_.height(anchor.slot)) / anchor.height) - 1.0);
    }
    return anchor.offset + static_cast<float>(by);
  };
  ScrollState& state = place.scroller.ensure<ScrollState>();
  const float offsetNow = moved(offset);
  const float targetNow = before.animating ? moved(target) : offsetNow;
  if (offsetNow == before.offset.y && (!before.animating || targetNow == before.target.y)) {
    return;
  }
  // (At the end: as far as is known before the next layout.)
  *place.span += offsetNow < kFarDown ? offsetNow - before.offset.y
                                      : static_cast<float>(offsets_.top(offsets_.size())) - place.span->y;
  state.offset.y = offsetNow;
  state.target.y = targetNow;
  place.scroller.modified<ScrollState>();
  markLayoutDirty(place.scroller);
  keepLayoutPlaces(place.container, place.scroller);
}

RowsInView VariedRows::view(const RowsPlace& place) const {
  if (!place.scroller.is_valid()) {
    return {};  // everything is shown
  }
  if (!place.span || (offsets_.estimate() <= 0.0F && offsets_.knownCount() < offsets_.size())) {
    return {.slots = {.first = 0, .end = static_cast<std::ptrdiff_t>(kFirstRows)}};
  }
  if (offsets_.size() == 0) {
    return {.slots = {.first = 0, .end = 0}};
  }
  const auto top = static_cast<double>(place.span->x);
  const std::size_t first = offsets_.slotAt(top);
  const bool whole = offsets_.top(first) >= top - 0.5;
  const auto end = static_cast<std::ptrdiff_t>(offsets_.slotAt(static_cast<double>(place.span->y))) + 1;
  return {.slots = {.first = std::max(static_cast<std::ptrdiff_t>(first) - kOverscanRows, std::ptrdiff_t{0}), .end = end + kOverscanRows},
          .first = std::min(whole ? first : first + 1, offsets_.size() - 1)};
}

std::size_t VariedRows::slotPageAfter(std::size_t slot, bool down) const {
  const std::size_t last = offsets_.size() - 1;
  if (viewHeight_ <= 0.0F) {
    return down ? last : 0;  // everything is shown
  }
  if (down) {
    if (slot >= last) {
      return last;
    }
    // The last one whole in a view that begins with this one.
    const double end = offsets_.top(slot) + static_cast<double>(viewHeight_) + 0.5;
    const std::size_t at = offsets_.slotAt(end);
    return std::clamp(offsets_.bottom(at) <= end || at == 0 ? at : at - 1, slot + 1, last);
  }
  if (slot == 0) {
    return 0;
  }
  const double begin = offsets_.bottom(slot) - static_cast<double>(viewHeight_) - 0.5;
  const std::size_t at = begin <= 0.0 ? 0 : offsets_.slotAt(begin);
  return std::min(begin <= 0.0 || offsets_.top(at) >= begin ? at : at + 1, slot - 1);
}

bool VariedRows::willShow(const RowsPlace& place, std::size_t slot) const {
  if (!place.span) {
    return true;
  }
  const ScrollState& state = place.scroller.get<ScrollState>();
  const double height = static_cast<double>(place.span->y - place.span->x);
  const float destination = state.destination().y;
  const double begin = destination >= kFarDown ? offsets_.top(offsets_.size()) - height
                                               : static_cast<double>(place.span->x) + static_cast<double>(destination - state.offset.y);
  const double top = offsets_.top(slot) - begin;
  const double bottom = offsets_.bottom(slot) - begin;
  return (top >= -0.5 && bottom <= height + 0.5) || (top <= 0.5 && bottom >= height - 0.5);
}

void VariedRows::remember(const RowsPlace& place) {
  if (!place.scroller.is_valid()) {
    viewHeight_ = 0.0F;
    return;
  }
  const ScrollState& state = place.scroller.get<ScrollState>();
  viewHeight_ = state.viewport.y;
  offset_ = {.offset = state.offset.y, .end = offsetEnds_};
  target_ = {.offset = state.destination().y, .end = targetEnds_};
}

std::optional<RowPlace> VariedRows::scrolledTo(const RowsPlace& place, const ItemKeys& keys) const {
  if (!place.span || place.span->x <= 0.0F || keys.size() == 0 || offsets_.size() != keys.size()) {
    return std::nullopt;
  }
  const ScrollState& state = place.scroller.get<ScrollState>();
  const double top = static_cast<double>(place.span->x) + static_cast<double>(state.destination().y - state.offset.y);
  const std::size_t slot = offsets_.slotAt(top);
  return RowPlace{.key = keys[slot], .into = static_cast<float>(top - offsets_.top(slot))};
}

bool VariedRows::scrollTo(RowsPlace& place, const ItemKeys& keys, const RowPlace& to) {
  if (!place.span || offsets_.estimate() <= 0.0F || keys.size() == 0) {
    return false;
  }
  if (const std::optional<std::size_t> slot = keys.find(to.key)) {
    ScrollState& state = place.scroller.ensure<ScrollState>();
    const double top = offsets_.top(*slot) + static_cast<double>(to.into);
    const float by = static_cast<float>(top - static_cast<double>(place.span->x));
    *place.span += by;
    state.offset.y = std::max(state.offset.y + by, 0.0F);
    state.target = state.offset;
    state.animating = false;
    pinned_ = slot;
    offsetEnds_ = targetEnds_ = false;
    place.scroller.modified<ScrollState>();
    markLayoutDirty(place.scroller);
  }
  return true;
}

}  // namespace plum::detail
