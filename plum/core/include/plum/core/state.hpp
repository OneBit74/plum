// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <atomic>
#include <cassert>
#include <concepts>
#include <cstdint>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

namespace plum {

namespace detail {

struct StateCellBase {
  std::uint64_t version{1};
  std::thread::id owner{std::this_thread::get_id()};
};

template <typename T>
struct StateCell : StateCellBase {
  explicit StateCell(T initial) : value(std::move(initial)) {}
  T value;
};

/// A state a running binding read, with the version it saw.
struct StateRead {
  std::shared_ptr<const StateCellBase> cell;
  std::uint64_t version{};
};

/// The reads of the binding running on this thread; null outside bindings.
inline thread_local std::vector<StateRead>* currentStateReads = nullptr;

/// Counts every change of any State in the program (UiSystem asks for a frame when it moved).
inline std::atomic<std::uint64_t> stateChangeCount{0};

inline void recordStateRead(const std::shared_ptr<const StateCellBase>& cell) {
  std::vector<StateRead>* reads = currentStateReads;
  if (reads == nullptr) {
    return;
  }
  for (const StateRead& read : *reads) {
    if (read.cell == cell) {
      return;
    }
  }
  reads->push_back({cell, cell->version});
}

inline void checkStateThread([[maybe_unused]] const StateCellBase& cell) {
  assert(cell.owner == std::this_thread::get_id() &&
         "a State was used on another thread than the one that created it; post to the UI thread (UiPoster)");
}

/// Records the State reads of everything run inside it (nested scopes restore the outer one).
class StateReadScope {
 public:
  explicit StateReadScope(std::vector<StateRead>& reads) : previous_(currentStateReads) { currentStateReads = &reads; }
  ~StateReadScope() { currentStateReads = previous_; }
  StateReadScope(const StateReadScope&) = delete;
  StateReadScope& operator=(const StateReadScope&) = delete;

 private:
  std::vector<StateRead>* previous_;
};

/// Whether every read still sees the version it saw.
[[nodiscard]] inline bool readsCurrent(const std::vector<StateRead>& reads) {
  for (const StateRead& read : reads) {
    if (read.cell->version != read.version) {
      return false;
    }
  }
  return true;
}

}  // namespace detail

/// A value the UI can follow: application state such as a setting, a document's title or a
/// download's progress. Bindings (ecs/bindings.hpp) show it in widgets and labels and write
/// back what the user changes, so one State replaces the hand-written observers that kept
/// several widgets in sync.
///
///     State<bool> sound{true};
///     bind(checkbox, &Checkbox::checked, sound);          // two-way
///     bindText(label, [=] { return sound.get() ? "Sound on" : "Sound off"; });
///     sound.set(false);                                    // both follow in this frame
///
/// A State is a handle: copies share one value (capture it in lambdas by value). Plain C++
/// without the ECS, so application models can own states without knowing the UI.
///
/// Threads: a State belongs to the thread that created it (the UI thread). Other threads
/// post their changes to it (UiPoster, ecs/ui_thread.hpp); debug builds assert on use
/// from another thread.
template <typename T>
class State {
 public:
  State()
    requires std::default_initializable<T>
      : State(T{}) {}
  explicit State(T initial) : cell_(std::make_shared<detail::StateCell<T>>(std::move(initial))) {}

  /// The value. Inside a binding the read is recorded: the binding runs again when this
  /// State changes.
  [[nodiscard]] const T& get() const {
    detail::checkStateThread(*cell_);
    detail::recordStateRead(cell_);
    return cell_->value;
  }
  /// The value without recording a read (a binding reading it this way does not follow it).
  [[nodiscard]] const T& peek() const {
    detail::checkStateThread(*cell_);
    return cell_->value;
  }

  /// Stores `value` (const like a shared_ptr's operator*: a State is a handle, so lambdas
  /// can capture it by value and set it). Returns whether it changed: a value equal to the current one (for
  /// types with ==) changes nothing and wakes no binding.
  bool set(T value) const {
    detail::checkStateThread(*cell_);
    if constexpr (std::equality_comparable<T>) {
      if (cell_->value == value) {
        return false;
      }
    }
    cell_->value = std::move(value);
    changed();
    return true;
  }

  /// Changes the value in place (e.g. `items.mutate([](auto& v) { v.push_back(x); })`);
  /// always counts as a change.
  template <typename Fn>
  void mutate(Fn&& fn) const {
    detail::checkStateThread(*cell_);
    std::forward<Fn>(fn)(cell_->value);
    changed();
  }

  /// Increases with every change (starts at 1).
  [[nodiscard]] std::uint64_t version() const {
    detail::checkStateThread(*cell_);
    return cell_->version;
  }
  /// Whether both handles share one value.
  [[nodiscard]] bool sameAs(const State& other) const { return cell_ == other.cell_; }

 private:
  void changed() const {
    ++cell_->version;
    detail::stateChangeCount.fetch_add(1, std::memory_order_relaxed);
  }

  std::shared_ptr<detail::StateCell<T>> cell_;
};

}  // namespace plum
