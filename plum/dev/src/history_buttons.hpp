// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <flecs.h>

#include "plum/core/undo.hpp"

namespace plum::dev {

/// The Inspector's Undo and Redo buttons: their tooltips name the step, dimmed without one.
class HistoryButtons {
 public:
  void open(flecs::entity parent, UndoStack& history, float textSize);
  void close();
  /// Once per frame, before the Inspector's update.
  void refresh() const;

 private:
  UndoStack* history_{nullptr};
  flecs::entity undo_;
  flecs::entity redo_;
};

}  // namespace plum::dev
