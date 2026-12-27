// SPDX-License-Identifier: MPL-2.0
#pragma once

// What is selected in the Inspector, and what was selected one after the other, to go back to
// an earlier selection and forward again, like the pages of a browser.

#include <cstddef>
#include <utility>
#include <vector>

#include <flecs.h>

namespace plum::dev {

/// The selected entities: the current one, which the panels that show one entity show, and
/// those selected besides it (mostly none).
struct Selection {
  flecs::entity current{};
  std::vector<flecs::entity> others{};

  // NOLINTNEXTLINE(google-explicit-constructor): one entity is a selection
  Selection(flecs::entity one = {}, std::vector<flecs::entity> more = {}) : current(one), others(std::move(more)) {}
  /// `entities`, the first of them the current one.
  [[nodiscard]] static Selection of(const std::vector<flecs::entity>& entities) {
    return entities.empty() ? Selection{} : Selection{entities.front(), {entities.begin() + 1, entities.end()}};
  }
  [[nodiscard]] bool is_valid() const { return current.is_valid(); }
  [[nodiscard]] bool several() const { return !others.empty(); }
  [[nodiscard]] std::size_t size() const { return current.is_valid() ? 1 + others.size() : 0; }
  /// The current one first.
  [[nodiscard]] std::vector<flecs::entity> all() const;
  [[nodiscard]] bool contains(flecs::entity entity) const;

  friend bool operator==(const Selection&, const Selection&) = default;
};

class SelectionTrail {
 public:
  /// Notes what is selected now; nothing happens when that is where the trail stands already, or
  /// nothing is selected. What was ahead is dropped. `walking`: the arrow keys went there through
  /// a tree. The rows of such a walk are one step, which stands for the last of them. So are
  /// several entities while some are added and others taken away.
  void record(const Selection& selected, bool walking);
  /// What a step back or forward from `selected` leads to; without a current entity: nowhere.
  /// Steps whose current entity was deleted are passed over, but stay in the trail: undo may
  /// bring it back. With nothing selected, back is what was selected last.
  [[nodiscard]] Selection previous(const Selection& selected) const;
  [[nodiscard]] Selection next(const Selection& selected) const;
  /// Goes there; the caller selects what they return, unless it is nothing.
  Selection goBack(const Selection& selected);
  Selection goForward(const Selection& selected);

  static constexpr std::size_t kMost = 100;  // steps kept; the oldest go first

 private:
  // Where a step leads; steps_.size(): nowhere.
  [[nodiscard]] std::size_t before(const Selection& selected) const;
  [[nodiscard]] std::size_t after(const Selection& selected) const;
  [[nodiscard]] Selection at(std::size_t step) const;
  Selection go(std::size_t step);

  std::vector<Selection> steps_;  // of the application's world
  std::size_t at_{0};             // where the trail stands (0 while it is empty)
  bool walking_{false};           // that step came from the arrow keys
};

}  // namespace plum::dev
