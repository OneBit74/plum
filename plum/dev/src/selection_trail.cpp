// SPDX-License-Identifier: MPL-2.0
#include "selection_trail.hpp"

#include <algorithm>
#include <iterator>

#include "tree_edit.hpp"

namespace plum::dev {
namespace {

// Whether `entity` can be selected.
bool isThere(flecs::entity entity) { return entity.is_alive() && !isSetAside(entity); }

// Whether a step may lead to `to`.
bool canSelect(const Selection& to, const Selection& selected) { return to != selected && isThere(to.current); }

// Whether `after` is `before` with some entities more or less, both several.
bool changedSet(const Selection& before, const Selection& after) {
  return before.several() && after.several() && std::ranges::any_of(after.all(), [&](flecs::entity e) { return before.contains(e); });
}

}  // namespace

std::vector<flecs::entity> Selection::all() const {
  std::vector<flecs::entity> found;
  if (current.is_valid()) {
    found.push_back(current);
    found.insert(found.end(), others.begin(), others.end());
  }
  return found;
}

bool Selection::contains(flecs::entity entity) const { return entity == current || std::ranges::contains(others, entity); }

void SelectionTrail::record(const Selection& selected, bool walking) {
  if (!selected.current.is_valid() || (!steps_.empty() && steps_[at_] == selected)) {
    return;
  }
  if (!steps_.empty()) {
    steps_.erase(std::next(steps_.begin(), static_cast<std::ptrdiff_t>(at_) + 1), steps_.end());
  }
  if (!steps_.empty() && changedSet(steps_.back(), selected)) {
    steps_.back() = selected;
    walking_ = false;
    return;
  }
  if (walking && walking_) {
    steps_.pop_back();  // the row the walk was at
    if (!steps_.empty() && steps_.back() == selected) {
      at_ = steps_.size() - 1;
      walking_ = false;  // back where it began: that step stays
      return;
    }
  }
  steps_.push_back(selected);
  if (steps_.size() > kMost) {
    steps_.erase(steps_.begin());
  }
  at_ = steps_.size() - 1;
  walking_ = walking;
}

std::size_t SelectionTrail::before(const Selection& selected) const {
  for (std::size_t end = steps_.empty() ? 0 : at_ + 1; end > 0; --end) {
    if (canSelect(steps_[end - 1], selected)) {
      return end - 1;
    }
  }
  return steps_.size();
}

std::size_t SelectionTrail::after(const Selection& selected) const {
  for (std::size_t step = at_ + 1; step < steps_.size(); ++step) {
    if (canSelect(steps_[step], selected)) {
      return step;
    }
  }
  return steps_.size();
}

Selection SelectionTrail::at(std::size_t step) const {
  Selection found = step < steps_.size() ? steps_[step] : Selection{};
  std::erase_if(found.others, [](flecs::entity e) { return !isThere(e); });
  return found;
}

Selection SelectionTrail::go(std::size_t step) {
  if (step < steps_.size()) {
    at_ = step;
    walking_ = false;
  }
  return at(step);
}

Selection SelectionTrail::previous(const Selection& selected) const { return at(before(selected)); }
Selection SelectionTrail::next(const Selection& selected) const { return at(after(selected)); }
Selection SelectionTrail::goBack(const Selection& selected) { return go(before(selected)); }
Selection SelectionTrail::goForward(const Selection& selected) { return go(after(selected)); }

}  // namespace plum::dev
