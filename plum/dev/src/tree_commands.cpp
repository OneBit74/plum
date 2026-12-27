// SPDX-License-Identifier: MPL-2.0
#include "tree_commands.hpp"

#include <algorithm>
#include <optional>
#include <vector>

#include "plum/ecs/interaction.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/widgets.hpp"
#include "entity_tree.hpp"
#include "panel_parts.hpp"

namespace plum::dev {

void TreeCommands::connect(flecs::entity tree, flecs::entity scroll, float textSize) {
  tree.observe<TreeMoveRequested>([this](TreeMoveRequested& dropped) {
    drop(dropped);
  });
  scroll.set<ContextMenu>({.items = treeMenuItems({}, {}), .textSize = textSize});
  tree.observe<ContextRequested>([this, tree, scroll](ContextRequested& request) {
    if (const flecs::entity row = treeRowAt(tree, request.position); row.is_valid()) {
      if (const flecs::entity entity = appEntity(row.get<TreeRow>().key); !state_.selectedAll().contains(entity)) {
        state_.select(entity);
      }
    }
    const Selection selected = state_.selectedAll();
    scroll.ensure<ContextMenu>().items =
        selected.several() ? treeMenuItemsForSeveral(outermostInOrder(selected.all()))
                           : treeMenuItems(selected.current, clipboard_.empty() ? flecs::entity{} : clipboard_.front());
    scroll.modified<ContextMenu>();
  });
  scroll.observe<MenuChosen>([this](MenuChosen& chosen) {
    if (const auto command = treeMenuCommand(chosen.path)) {
      run(*command);
    }
  });
  tree.observe<KeyInput>([this](KeyInput& input) { onKey(input); });
  tree.observe<TreeSelectionChanged>([this, tree](TreeSelectionChanged& changed) { choose(tree, changed.key); });
}

void TreeCommands::choose(flecs::entity tree, std::uint64_t key) {
  const ItemSelection& chosen = tree.get<TreeView>().selection;
  Selection selected{appEntity(key)};
  if (!std::ranges::contains(chosen.keys, key) && chosen.current == key) {  // taken out of the selection
    selected.current = chosen.keys.empty() ? flecs::entity{} : appEntity(chosen.keys.back());
  }
  if (std::ranges::contains(chosen.keys, selected.current.id())) {
    for (const std::uint64_t other : chosen.keys) {
      if (other != selected.current.id()) {
        selected.others.push_back(appEntity(other));
      }
    }
  }
  state_.selected = std::move(selected);
  picked_();
}

void TreeCommands::drop(const TreeMoveRequested& dropped) {
  const flecs::entity target = appEntity(dropped.target);
  if (dropped.keys.size() < 2) {
    const flecs::entity entity = appEntity(dropped.keys.empty() ? dropped.key : dropped.keys.front());
    if (!refuseMove(entity)) {
      editor_.move(entity, target, dropped.place);
    }
    return;
  }
  std::vector<flecs::entity> entities;
  for (const std::uint64_t key : dropped.keys) {
    entities.push_back(appEntity(key));
  }
  refused_(StructureEditor::moveProblem(entities, target, dropped.place));
  (void)editor_.move(entities, target, dropped.place);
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
  refused_(inheritedProblem(entity));
  return true;
}

bool TreeCommands::runForSeveral(TreeMenu command) {
  const Selection selected = state_.selectedAll();
  const bool pastesSeveral = command == TreeMenu::Paste && clipboard_.size() > 1;
  if (!selected.several() && !pastesSeveral) {
    return false;
  }
  const std::vector<flecs::entity> entities = outermostInOrder(selected.all());
  std::string problem;
  Selection next;
  switch (command) {
    case TreeMenu::Duplicate:
      problem = StructureEditor::copyProblem(entities);
      next = Selection::of(editor_.duplicate(entities));
      break;
    case TreeMenu::Copy:
    case TreeMenu::Cut:
      problem = command == TreeMenu::Copy ? StructureEditor::copyProblem(entities) : StructureEditor::placeProblem(entities);
      if (problem.empty()) {
        clipboard_ = entities;
        cut_ = command == TreeMenu::Cut;
      }
      break;
    case TreeMenu::Paste:
      if (selected.several()) {
        problem = "Select one entity to paste into.";
      } else if (cut_) {
        problem = StructureEditor::moveProblem(clipboard_, selected.current, TreeDropPlace::Inside);
        if (editor_.move(clipboard_, selected.current, TreeDropPlace::Inside)) {
          next = Selection::of(clipboard_);
          cut_ = false;  // pasted again, they are copied
        }
      } else {
        problem = StructureEditor::pasteProblem(clipboard_, selected.current);
        next = Selection::of(editor_.paste(clipboard_, selected.current));
      }
      break;
    case TreeMenu::MoveUp:
    case TreeMenu::MoveDown:
      problem = StructureEditor::placeProblem(entities);
      (void)editor_.step(entities, command == TreeMenu::MoveUp ? -1 : 1);
      break;
    case TreeMenu::Delete: {
      problem = StructureEditor::removeProblem(entities);
      const flecs::entity first = entities.front();
      const flecs::entity parent = first.has<Template>() ? flecs::entity{} : first.parent();
      const bool files = std::ranges::any_of(entities, [](flecs::entity e) { return e.has<TemplateSource>(); });
      if (editor_.remove(entities)) {
        if (files) {
          problem = "The templates' files stay.";
        }
        state_.select(parent);
      }
      break;
    }
    case TreeMenu::AddChild:
    case TreeMenu::AddInstance:
    case TreeMenu::MakeTemplate:
    case TreeMenu::MakeVariant:
    case TreeMenu::EditTemplate:
    case TreeMenu::PinDetails:
    case TreeMenu::PinRender:
      problem = "Select one entity for this.";
      break;
  }
  refused_(problem);
  if (next.is_valid()) {
    state_.select(next);
  }
  return true;
}

// A structure edit of the selection (menu or key), then the selection where the edit went.
void TreeCommands::run(const TreeCommand& chosen) {
  const TreeMenu command = chosen.command;
  if (runForSeveral(command)) {
    return;
  }
  const flecs::entity target = state_.selection();
  const flecs::entity copied = clipboard_.empty() ? flecs::entity{} : clipboard_.front();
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
        clipboard_ = {target};
        cut_ = command == TreeMenu::Cut && !refuseMove(target) && StructureEditor::canPlace(target);
      }
      break;
    case TreeMenu::Paste:
      if (cut_ && editor_.move(copied, target, TreeDropPlace::Inside)) {
        next = copied;
        cut_ = false;  // pasted again, it is copied
      } else if (!cut_) {
        next = editor_.paste(copied, target);
      }
      break;
    case TreeMenu::MoveUp:
    case TreeMenu::MoveDown:
      if (!refuseMove(target)) {
        editor_.step(target, command == TreeMenu::MoveUp ? -1 : 1);
      }
      break;
    case TreeMenu::PinDetails:
    case TreeMenu::PinRender:
      pin_(target, command == TreeMenu::PinDetails ? PinKind::Details : PinKind::Render);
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
// modifier D, C, X, V). Alt+arrows are the tree's own: they come as TreeMoveRequested.
void TreeCommands::onKey(KeyInput& input) {
  const KeyEvent& key = input.event;
  if (key.action == KeyAction::Release) {
    return;
  }
  const ShortcutStyle style = shortcutStyleOf(state_.window.world());
  const bool primary = primaryModifier(key.modifiers, style) && !key.modifiers.alt && !key.modifiers.shift;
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
  }
  if (command) {
    input.handled = true;
    run({.command = *command});
  }
}

}  // namespace plum::dev
