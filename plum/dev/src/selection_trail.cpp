// SPDX-License-Identifier: MPL-2.0
#include "selection_trail.hpp"

#include <iterator>

#include "tree_edit.hpp"

namespace plum::dev {
namespace {

// Whether a step may lead to `entity`.
bool canSelect(flecs::entity entity, flecs::entity selected) {
  return entity != selected && entity.is_alive() && !isSetAside(entity);
}

}  // namespace

void SelectionTrail::record(flecs::entity selected, bool walking) {
  if (!selected.is_valid() || (!steps_.empty() && steps_[at_] == selected)) {
    return;
  }
  if (!steps_.empty()) {
    steps_.erase(std::next(steps_.begin(), static_cast<std::ptrdiff_t>(at_) + 1), steps_.end());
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

std::size_t SelectionTrail::before(flecs::entity selected) const {
  for (std::size_t end = steps_.empty() ? 0 : at_ + 1; end > 0; --end) {
    if (canSelect(steps_[end - 1], selected)) {
      return end - 1;
    }
  }
  return steps_.size();
}

std::size_t SelectionTrail::after(flecs::entity selected) const {
  for (std::size_t step = at_ + 1; step < steps_.size(); ++step) {
    if (canSelect(steps_[step], selected)) {
      return step;
    }
  }
  return steps_.size();
}

flecs::entity SelectionTrail::at(std::size_t step) const { return step < steps_.size() ? steps_[step] : flecs::entity{}; }

flecs::entity SelectionTrail::go(std::size_t step) {
  if (step < steps_.size()) {
    at_ = step;
    walking_ = false;
  }
  return at(step);
}

flecs::entity SelectionTrail::previous(flecs::entity selected) const { return at(before(selected)); }
flecs::entity SelectionTrail::next(flecs::entity selected) const { return at(after(selected)); }
flecs::entity SelectionTrail::goBack(flecs::entity selected) { return go(before(selected)); }
flecs::entity SelectionTrail::goForward(flecs::entity selected) { return go(after(selected)); }

}  // namespace plum::dev
