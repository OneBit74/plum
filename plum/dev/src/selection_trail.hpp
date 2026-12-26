// SPDX-License-Identifier: MPL-2.0
#pragma once

// The entities selected in the Inspector one after the other, to go back to an earlier one
// and forward again, like the pages of a browser.

#include <cstddef>
#include <vector>

#include <flecs.h>

namespace plum::dev {

class SelectionTrail {
 public:
  /// Notes what is selected now; nothing happens when that is where the trail stands already, or
  /// nothing is selected. What was ahead is dropped. `walking`: the arrow keys went there through
  /// a tree. The rows of such a walk are one step, which stands for the last of them.
  void record(flecs::entity selected, bool walking);
  /// The entity a step back or forward from `selected` leads to; invalid: none. Deleted ones are
  /// passed over, but stay in the trail: undo may bring them back. With nothing selected, back
  /// is what was selected last.
  [[nodiscard]] flecs::entity previous(flecs::entity selected) const;
  [[nodiscard]] flecs::entity next(flecs::entity selected) const;
  /// Goes there; the caller selects what they return, unless it is invalid.
  flecs::entity goBack(flecs::entity selected);
  flecs::entity goForward(flecs::entity selected);

  static constexpr std::size_t kMost = 100;  // steps kept; the oldest go first

 private:
  // Where a step leads; steps_.size(): nowhere.
  [[nodiscard]] std::size_t before(flecs::entity selected) const;
  [[nodiscard]] std::size_t after(flecs::entity selected) const;
  [[nodiscard]] flecs::entity at(std::size_t step) const;
  flecs::entity go(std::size_t step);

  std::vector<flecs::entity> steps_;  // of the application's world
  std::size_t at_{0};                 // where the trail stands (0 while it is empty)
  bool walking_{false};               // that step came from the arrow keys
};

}  // namespace plum::dev
