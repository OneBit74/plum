// Undo for the ECS: field changes and shortcuts. See undo.hpp.
#include "plum/ecs/undo.hpp"

#include <memory>
#include <utility>

#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"

namespace plum {

FieldChange::FieldChange(flecs::entity entity, flecs::entity component, std::string path, std::string before,
                         std::string after)
    : entity_(entity),
      component_(component),
      path_(std::move(path)),
      before_(std::move(before)),
      after_(std::move(after)) {}

void FieldChange::undo() { writeField(entity_, component_, path_, before_); }

void FieldChange::redo() { writeField(entity_, component_, path_, after_); }

bool FieldChange::absorb(UndoCommand& next) {
  auto* change = dynamic_cast<FieldChange*>(&next);
  if (change == nullptr || change->entity_ != entity_ || change->component_ != component_ || change->path_ != path_) {
    return false;
  }
  after_ = change->after_;
  return true;
}

bool writeField(UndoStack& stack, std::string label, flecs::entity entity, flecs::entity component,
                std::string_view path, std::string_view json, bool mergeable) {
  std::optional<std::string> before = readField(entity, component, path);
  if (!before || !writeField(entity, component, path, json)) {
    return false;
  }
  std::optional<std::string> after = readField(entity, component, path);
  if (after && *after != *before) {
    stack.push(std::move(label),
               std::make_unique<FieldChange>(entity, component, std::string{path}, std::move(*before), std::move(*after)),
               mergeable);
  }
  return true;
}

std::optional<UndoShortcut> undoShortcut(const KeyEvent& key, ShortcutStyle style) {
  if (key.action == KeyAction::Release || !primaryModifier(key.modifiers, style) || key.modifiers.alt) {
    return std::nullopt;
  }
  if (key.key == Key::Z) {
    return key.modifiers.shift ? UndoShortcut::Redo : UndoShortcut::Undo;
  }
  if (key.key == Key::Y && style != ShortcutStyle::Mac && !key.modifiers.shift) {
    return UndoShortcut::Redo;
  }
  return std::nullopt;
}

void useUndoStack(flecs::entity scope, UndoStack& stack) {
  scope.observe<KeyInput>([&stack, scope](KeyInput& input) {
    if (input.handled) {
      return;
    }
    const std::optional<UndoShortcut> shortcut = undoShortcut(input.event, shortcutStyleOf(scope.world()));
    if (!shortcut) {
      return;
    }
    if (*shortcut == UndoShortcut::Undo) {
      stack.undo();
    } else {
      stack.redo();
    }
    input.handled = true;  // also when there is nothing to undo: the key was meant for this stack
  });
  // A press inside the scope (Pressed is added to what the pointer pressed) ends merging.
  scope.world()
      .observer()
      .with<Pressed>()
      .event(flecs::OnAdd)
      .each([&stack, scope](flecs::entity pressed) {
        for (flecs::entity e = pressed; e.is_valid(); e = e.parent()) {
          if (e == scope) {
            stack.endMerge();
            return;
          }
        }
      })
      .child_of(scope);
}

}  // namespace plum
