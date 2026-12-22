// SPDX-License-Identifier: MPL-2.0
#include "tree_commands.hpp"

#include <optional>
#include <vector>

#include "plum/ecs/interaction.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/widgets.hpp"
#include "panel_parts.hpp"

namespace plum::dev {

void TreeCommands::connect(flecs::entity tree, flecs::entity scroll, float textSize) {
  tree.observe<TreeItemDropped>([this](TreeItemDropped& dropped) {
    if (!refuseMove(appEntity(dropped.key))) {
      editor_.move(appEntity(dropped.key), appEntity(dropped.target), dropped.place);
    }
  });
  scroll.set<ContextMenu>({.items = treeMenuItems({}, {}), .size = textSize});
  tree.observe<ContextRequested>([this, tree, scroll](ContextRequested& request) {
    if (const flecs::entity row = treeRowAt(tree, request.position); row.is_valid()) {
      state_.select(appEntity(row.get<TreeRow>().key));
    }
    scroll.ensure<ContextMenu>().items = treeMenuItems(state_.selection(), clipboard_);
    scroll.modified<ContextMenu>();
  });
  scroll.observe<MenuChosen>([this](MenuChosen& chosen) {
    if (const auto command = treeMenuCommand(chosen.path)) {
      run(*command);
    }
  });
  tree.observe<KeyInput>([this](KeyInput& input) { onKey(input); });
  tree.observe<TreeSelectionChanged>([this](TreeSelectionChanged& changed) {
    state_.selected = flecs::entity{state_.appRoot.world().c_ptr(), changed.key};
    picked_(state_.selected);
  });
}

// The application's entity with id `key` (the tree's keys).
flecs::entity TreeCommands::appEntity(std::uint64_t key) const {
  return state_.appRoot.is_valid() ? flecs::entity{state_.appRoot.world().c_ptr(), key} : flecs::entity{};
}

bool TreeCommands::refuseMove(flecs::entity entity) {
  if (!isInherited(entity)) {
    refused_("");
    return false;
  }
  const flecs::entity from = templateOf(entity);
  refused_("It stays where " + std::string{from.name().c_str()} + " has it: a template file cannot move it. "
           "Move it there, or leave it out here (Delete) and add another.");
  return true;
}

// A structure edit of the selection (menu or key), then the selection where the edit went.
void TreeCommands::run(const TreeCommand& chosen) {
  const TreeMenu command = chosen.command;
  const flecs::entity target = state_.selection();
  flecs::entity next;
  switch (command) {
    case TreeMenu::AddChild: next = editor_.add(target, chosen.kind); break;
    case TreeMenu::AddInstance: {
      flecs::world app = state_.appRoot.world();
      if (const std::vector<flecs::entity> all = templatesOf(app); chosen.index < all.size()) {
        next = editor_.addInstance(target, all[chosen.index]);
      }
      break;
    }
    case TreeMenu::MakeTemplate: next = editor_.makeTemplate(target); break;
    case TreeMenu::MakeVariant: next = editor_.variant(target); break;
    case TreeMenu::EditTemplate:
      if (templateOf(target).is_valid()) {
        next = target.world().entity(target.get<InstanceOf>().node);
      }
      break;
    case TreeMenu::Duplicate: next = editor_.duplicate(target); break;
    case TreeMenu::Copy:
    case TreeMenu::Cut:
      if (StructureEditor::canCopy(target)) {
        clipboard_ = target;
        cut_ = command == TreeMenu::Cut && !refuseMove(target) && StructureEditor::canPlace(target);
      }
      break;
    case TreeMenu::Paste:
      if (cut_ && editor_.move(clipboard_, target, TreeDropPlace::Inside)) {
        next = clipboard_;
        cut_ = false;  // pasted again, it is copied
      } else if (!cut_) {
        next = editor_.paste(clipboard_, target);
      }
      break;
    case TreeMenu::MoveUp:
    case TreeMenu::MoveDown:
      if (!refuseMove(target)) {
        editor_.step(target, command == TreeMenu::MoveUp ? -1 : 1);
      }
      break;
    case TreeMenu::Delete: {
      if (target.is_valid() && target.has<Template>()) {
        removeTemplate_(target);
        break;
      }
      const flecs::entity parent = target.is_valid() ? target.parent() : flecs::entity{};
      if (editor_.remove(target)) {
        next = parent;  // before: the deleted entity is set aside elsewhere
      }
      break;
    }
  }
  if (next.is_valid()) {
    state_.select(next);
  }
}

// Keys on the tree for structure editing (Delete, and with the platform's primary
// modifier D, C, X, V; Alt+Up/Down move among the siblings).
void TreeCommands::onKey(KeyInput& input) {
  const KeyEvent& key = input.event;
  if (key.action == KeyAction::Release) {
    return;
  }
  const ShortcutStyle style = shortcutStyleOf(state_.window.world());
  const bool primary = primaryModifier(key.modifiers, style) && !key.modifiers.alt && !key.modifiers.shift;
  const bool alt = key.modifiers.alt && !key.modifiers.control && !key.modifiers.super && !key.modifiers.shift;
  std::optional<TreeMenu> command;
  if (key.key == Key::Delete && key.modifiers == KeyModifiers{}) {
    command = TreeMenu::Delete;
  } else if (primary && key.key == Key::D) {
    command = TreeMenu::Duplicate;
  } else if (primary && key.key == Key::C) {
    command = TreeMenu::Copy;
  } else if (primary && key.key == Key::X) {
    command = TreeMenu::Cut;
  } else if (primary && key.key == Key::V) {
    command = TreeMenu::Paste;
  } else if (alt && key.key == Key::Up) {
    command = TreeMenu::MoveUp;
  } else if (alt && key.key == Key::Down) {
    command = TreeMenu::MoveDown;
  }
  if (command) {
    input.handled = true;
    run({.command = *command});
  }
}

}  // namespace plum::dev
