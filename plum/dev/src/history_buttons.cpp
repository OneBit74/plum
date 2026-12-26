// SPDX-License-Identifier: MPL-2.0
#include "history_buttons.hpp"

#include "plum/ecs/interaction.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"
#include "panel_parts.hpp"

namespace plum::dev {

void HistoryButtons::open(flecs::entity parent, UndoStack& history, float textSize) {
  history_ = &history;
  const ButtonStyle small{.textSize = textSize, .padding = {10.0F, 3.0F, 10.0F, 3.0F}};
  undo_ = compose(makeButton(parent, "Undo", small), Tooltip{});
  redo_ = compose(makeButton(parent, "Redo", small), Tooltip{});
  undo_.observe<Click>([&history](Click&) { history.undo(); });
  redo_.observe<Click>([&history](Click&) { history.redo(); });
}

void HistoryButtons::close() {
  undo_ = {};
  redo_ = {};
}

void HistoryButtons::refresh() const {
  if (!undo_.is_alive()) {
    return;
  }
  const bool undo = history_->canUndo().get();
  const bool redo = history_->canRedo().get();
  setTip(undo_, undo ? "Undo " + history_->undoLabel().get() : "Nothing to undo");
  setTip(redo_, redo ? "Redo " + history_->redoLabel().get() : "Nothing to redo");
  setAvailable(undo_, undo);
  setAvailable(redo_, redo);
}

}  // namespace plum::dev
