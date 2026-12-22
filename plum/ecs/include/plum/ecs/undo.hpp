// SPDX-License-Identifier: MPL-2.0
#pragma once

// Undo for the ECS: component field changes as undo steps (through reflection, see
// reflection.hpp) and the undo/redo keyboard shortcuts. The stack itself is
// plum/core/undo.hpp.
//
//     plum::UndoStack history;
//     plum::useUndoStack(window, history);  // Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y (Cmd on a Mac) inside `window`
//     plum::writeField<plum::BoxVisual>(history, "Resize", box, "size", R"({"x":60, "y":20})");

#include <optional>
#include <string>
#include <string_view>

#include <flecs.h>

#include "plum/core/undo.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/platform/input.hpp"

namespace plum {

/// A field of an entity's component changed from one JSON value to another (see
/// writeField()); undo and redo write the values back with writeField(), so the engine's
/// rules apply. Nothing happens once the entity or its component is gone. Consecutive
/// mergeable changes of the same field merge.
class FieldChange final : public UndoCommand {
 public:
  FieldChange(flecs::entity entity, flecs::entity component, std::string path, std::string before, std::string after);
  void undo() override;
  void redo() override;
  bool absorb(UndoCommand& next) override;

 private:
  flecs::entity entity_;
  flecs::entity component_;
  std::string path_;
  std::string before_;
  std::string after_;
};

/// writeField() as an undoable step labeled `label`: records the field's value before and
/// after. Returns whether the field was written (nothing is recorded otherwise, nor when
/// the value did not change). `mergeable`: continues the previous change of the same field
/// (a drag, typing; see UndoStack::push).
bool writeField(UndoStack& stack, std::string label, flecs::entity entity, flecs::entity component,
                std::string_view path, std::string_view json, bool mergeable = false);

template <typename C>
bool writeField(UndoStack& stack, std::string label, flecs::entity entity, std::string_view path,
                std::string_view json, bool mergeable = false) {
  return writeField(stack, std::move(label), entity, entity.world().component<C>(), path, json, mergeable);
}

enum class UndoShortcut : std::uint8_t { Undo, Redo };

/// Whether `key` is the undo or redo shortcut in `style`: Ctrl+Z undoes, Ctrl+Shift+Z and
/// Ctrl+Y redo (Cmd instead of Ctrl on a Mac, where Cmd+Y is not redo). Presses and
/// repeats count, releases do not.
[[nodiscard]] std::optional<UndoShortcut> undoShortcut(const KeyEvent& key, ShortcutStyle style);

/// Connects `stack` to the part of the UI under `scope` (a window, a document view; the
/// root for the whole application):
/// - the undo shortcuts inside it undo and redo `stack`, in the world's shortcut style
///   (keys from the focused entity bubble up to `scope`; with nothing focused keys go to
///   the root). A focused text field handles them first, for its own text.
/// - every separate user action inside it (a UserAction: pointer presses, key presses
///   outside text fields, screen-reader actions, and what the application reports with
///   emitUserAction()) ends merging (UndoStack::endMerge). So a drag, a held key or a typing
///   burst is one step, and each click, key press or screen-reader step starts a new one.
/// `stack` must outlive `scope`; both connections end when `scope` is deleted.
void useUndoStack(flecs::entity scope, UndoStack& stack);

}  // namespace plum
