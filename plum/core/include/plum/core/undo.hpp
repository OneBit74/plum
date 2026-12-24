// SPDX-License-Identifier: MPL-2.0
#pragma once

// Undo and redo for applications and tools (design: docs/design/dev-mode-and-templates.md,
// part P). An UndoStack holds steps; a step is one or more commands made by one user
// action ("Move Button": every frame of a drag), undone and redone together.
//
//     plum::UndoStack history;
//     history.perform("Rename", std::make_unique<RenameCommand>(item, "New"));  // does it, records it
//     plum::setState(history, "Volume", volume, 0.8F);  // a State change as a step
//     history.undo();
//
// The stack does not know the ECS: plum/ecs/undo.hpp adds component field changes and the
// keyboard shortcuts. Which stack a shortcut goes to is the application's choice (one per
// document or window); text fields keep their own undo while they have focus.

#include <cassert>
#include <cstddef>
#include <deque>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "plum/core/state.hpp"

namespace plum {

/// One reversible change. The stack calls undo() and redo() in turn, starting with
/// undo() (commands are pushed after their change was made).
class UndoCommand {
 public:
  UndoCommand() = default;
  UndoCommand(const UndoCommand&) = delete;
  UndoCommand& operator=(const UndoCommand&) = delete;
  UndoCommand(UndoCommand&&) = delete;
  UndoCommand& operator=(UndoCommand&&) = delete;
  virtual ~UndoCommand() = default;

  virtual void undo() = 0;
  virtual void redo() = 0;
  /// Takes `next`, a later change pushed as mergeable, into this command when both change
  /// the same thing (this command then ends where `next` ends); returns whether it did.
  virtual bool absorb(UndoCommand& /*next*/) { return false; }
};

/// A list of steps with a position: undo() goes back one step, redo() forward again;
/// pushing a new step drops the steps that could be redone.
class UndoStack {
 public:
  /// Records a change that was already made, as a step of its own, or as part of the open
  /// group. `mergeable`: the change continues the previous one (the next value of a drag
  /// or of typing) and joins its step if that step is still open and its last command
  /// absorbs it. A step stays open for merging until a push that does not merge, an undo,
  /// a redo or endMerge().
  void push(std::string label, std::unique_ptr<UndoCommand> command, bool mergeable = false);
  /// Makes the change (command->redo()) and records it like push().
  void perform(std::string label, std::unique_ptr<UndoCommand> command, bool mergeable = false) {
    if (applying_) {
      return;  // a change made while undoing or redoing is part of that, not a new step
    }
    command->redo();
    push(std::move(label), std::move(command), mergeable);
  }
  /// Ends merging: the next mergeable push starts a new step (call it when a drag ends or
  /// a field loses focus).
  void endMerge() { mergeOpen_ = false; }

  /// Starts a group: until the matching endGroup(), pushes add to one step with `label`
  /// (groups inside groups add to the outermost). An empty group adds no step.
  void beginGroup(std::string label);
  void endGroup();

  /// Undoes the step before the position (its commands in reverse order); false if there
  /// is none or a group is open.
  bool undo();
  /// Redoes the step after the position; false if there is none or a group is open.
  bool redo();

  /// Marks the current position as saved: clean() is true while the stack is back there.
  void markClean();
  /// Forgets every step (and the saved position, unless the stack was clean).
  void clear();
  /// At most `steps` steps are kept; older ones are dropped (0: no limit, the default).
  void setLimit(std::size_t steps);

  [[nodiscard]] std::size_t undoCount() const { return position_; }
  [[nodiscard]] std::size_t redoCount() const { return steps_.size() - position_; }
  [[nodiscard]] bool applying() const { return applying_; }

  /// For binding menus and buttons (bindShown, bindText, bindWith): kept current by every
  /// operation on the stack.
  [[nodiscard]] const State<bool>& canUndo() const { return canUndo_; }
  [[nodiscard]] const State<bool>& canRedo() const { return canRedo_; }
  /// The label of the step undo() would undo, or redo() redo ("" when there is none).
  [[nodiscard]] const State<std::string>& undoLabel() const { return undoLabel_; }
  [[nodiscard]] const State<std::string>& redoLabel() const { return redoLabel_; }
  /// Whether the position is the one markClean() marked (true for a new stack).
  [[nodiscard]] const State<bool>& clean() const { return clean_; }

 private:
  struct Step {
    std::string label;
    std::vector<std::unique_ptr<UndoCommand>> commands;
  };

  void addStep(Step step);
  void publish();

  std::deque<Step> steps_;
  std::size_t position_{0};
  // The position markClean() marked; kNone when that position is gone (dropped by the
  // limit, or replaced by new steps after undoing past it).
  static constexpr std::size_t kNone = static_cast<std::size_t>(-1);
  std::size_t cleanAt_{0};
  std::size_t limit_{0};
  bool mergeOpen_{false};
  bool applying_{false};
  int groupDepth_{0};
  Step group_;
  State<bool> canUndo_{false};
  State<bool> canRedo_{false};
  State<std::string> undoLabel_{std::string{}};
  State<std::string> redoLabel_{std::string{}};
  State<bool> clean_{true};
};

/// Groups the pushes of a scope into one step (beginGroup/endGroup).
class UndoGroup {
 public:
  UndoGroup(UndoStack& stack, std::string label) : stack_(stack) { stack_.beginGroup(std::move(label)); }
  UndoGroup(const UndoGroup&) = delete;
  UndoGroup& operator=(const UndoGroup&) = delete;
  UndoGroup(UndoGroup&&) = delete;
  UndoGroup& operator=(UndoGroup&&) = delete;
  // NOLINTNEXTLINE(bugprone-exception-escape): only without memory
  ~UndoGroup() { stack_.endGroup(); }

 private:
  UndoStack& stack_;
};

/// A State's change from one value to another; consecutive mergeable changes of the same
/// State merge.
template <typename T>
class StateChange final : public UndoCommand {
 public:
  StateChange(State<T> state, T before, T after)
      : state_(std::move(state)), before_(std::move(before)), after_(std::move(after)) {}
  void undo() override { state_.set(before_); }
  void redo() override { state_.set(after_); }
  bool absorb(UndoCommand& next) override {
    auto* change = dynamic_cast<StateChange*>(&next);
    if (change == nullptr || !change->state_.sameAs(state_)) {
      return false;
    }
    after_ = change->after_;
    return true;
  }

 private:
  State<T> state_;
  T before_;
  T after_;
};

/// Sets `state` to `value` as an undoable step (nothing when it already has the value).
/// Returns whether it changed.
template <typename T>
bool setState(UndoStack& stack, std::string label, const State<T>& state, std::type_identity_t<T> value, bool mergeable = false) {
  if constexpr (std::equality_comparable<T>) {
    if (state.peek() == value) {
      return false;
    }
  }
  stack.perform(std::move(label), std::make_unique<StateChange<T>>(state, state.peek(), std::move(value)), mergeable);
  return true;
}

// --- Implementation ---

inline void UndoStack::push(std::string label, std::unique_ptr<UndoCommand> command, bool mergeable) {
  if (applying_ || command == nullptr) {
    return;
  }
  if (groupDepth_ > 0) {
    std::vector<std::unique_ptr<UndoCommand>>& commands = group_.commands;
    if (!(mergeable && !commands.empty() && commands.back()->absorb(*command))) {
      commands.push_back(std::move(command));
    }
    return;
  }
  if (mergeable && mergeOpen_ && position_ > 0 && position_ == steps_.size() &&
      steps_.back().commands.back()->absorb(*command)) {
    if (cleanAt_ == position_) {
      cleanAt_ = kNone;  // the saved state was the step before the merge
    }
    publish();
    return;
  }
  Step step{.label = std::move(label), .commands = {}};
  step.commands.push_back(std::move(command));
  addStep(std::move(step));
  mergeOpen_ = mergeable;
}

inline void UndoStack::addStep(Step step) {
  if (cleanAt_ != kNone && cleanAt_ > position_) {
    cleanAt_ = kNone;  // the saved position was among the dropped redo steps
  }
  steps_.erase(steps_.begin() + static_cast<std::ptrdiff_t>(position_), steps_.end());
  steps_.push_back(std::move(step));
  ++position_;
  if (limit_ > 0) {
    while (steps_.size() > limit_) {
      steps_.pop_front();
      --position_;
      if (cleanAt_ != kNone) {
        cleanAt_ = cleanAt_ == 0 ? kNone : cleanAt_ - 1;
      }
    }
  }
  publish();
}

inline void UndoStack::beginGroup(std::string label) {
  if (groupDepth_++ == 0) {
    group_ = Step{.label = std::move(label), .commands = {}};
  }
}

inline void UndoStack::endGroup() {
  assert(groupDepth_ > 0 && "endGroup() without beginGroup()");
  if (groupDepth_ == 0) {
    return;
  }
  --groupDepth_;
  if (groupDepth_ > 0) {
    return;
  }
  Step step = std::move(group_);
  group_ = {};
  if (!step.commands.empty()) {
    addStep(std::move(step));
  }
  mergeOpen_ = false;
}

inline bool UndoStack::undo() {
  if (groupDepth_ > 0 || position_ == 0) {
    return false;
  }
  mergeOpen_ = false;
  --position_;
  applying_ = true;
  std::vector<std::unique_ptr<UndoCommand>>& commands = steps_[position_].commands;
  for (auto it = commands.rbegin(); it != commands.rend(); ++it) {
    (*it)->undo();
  }
  applying_ = false;
  publish();
  return true;
}

inline bool UndoStack::redo() {
  if (groupDepth_ > 0 || position_ == steps_.size()) {
    return false;
  }
  mergeOpen_ = false;
  applying_ = true;
  for (const std::unique_ptr<UndoCommand>& command : steps_[position_].commands) {
    command->redo();
  }
  applying_ = false;
  ++position_;
  publish();
  return true;
}

inline void UndoStack::markClean() {
  cleanAt_ = position_;
  mergeOpen_ = false;  // a later change is a change against the saved state
  publish();
}

inline void UndoStack::clear() {
  const bool wasClean = cleanAt_ == position_;
  steps_.clear();
  position_ = 0;
  cleanAt_ = wasClean ? 0 : kNone;
  mergeOpen_ = false;
  publish();
}

inline void UndoStack::setLimit(std::size_t steps) {
  limit_ = steps;
  while (limit_ > 0 && steps_.size() > limit_) {
    // Drop from the undo end first, then from the redo end.
    if (position_ > 0) {
      steps_.pop_front();
      --position_;
      if (cleanAt_ != kNone) {
        cleanAt_ = cleanAt_ == 0 ? kNone : cleanAt_ - 1;
      }
    } else {
      steps_.pop_back();
      if (cleanAt_ != kNone && cleanAt_ > steps_.size()) {
        cleanAt_ = kNone;
      }
    }
  }
  publish();
}

inline void UndoStack::publish() {
  canUndo_.set(position_ > 0);
  canRedo_.set(position_ < steps_.size());
  undoLabel_.set(position_ > 0 ? steps_[position_ - 1].label : std::string{});
  redoLabel_.set(position_ < steps_.size() ? steps_[position_].label : std::string{});
  clean_.set(cleanAt_ == position_);
}

}  // namespace plum
