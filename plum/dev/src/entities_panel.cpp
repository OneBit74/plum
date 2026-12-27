// SPDX-License-Identifier: MPL-2.0
#include "entities_panel.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/ecs/ui_texture.hpp"
#include "panel_parts.hpp"
#include "tree_edit.hpp"

namespace plum::dev {

void EntitiesPanel::open(flecs::entity page, float textSize) {
  page_ = page;
  spawn(page, TextField{.textSize = textSize, .placeholder = "Filter"}).observe<TextChanged>([this](flecs::entity field) {
    setFilterText(field.get<TextField>().text);
  });
  const flecs::entity options =
      spawn(page, LayoutContainer{.direction = LayoutDirection::Row, .gap = 12, .align = LayoutAlign::Center, .wrap = true});
  spawn(options, Checkbox{.checked = filter_.widgetParts, .label = "Widget parts", .textSize = textSize},
        Tooltip{.text = "Show the entities widgets make for themselves (labels, knobs, rows...)"})
      .observe<Toggled>([this](Toggled& toggled) {
        filter_.widgetParts = toggled.on;
        refresh();
      });
  spawn(options, Checkbox{.checked = filter_.internals, .label = "Observers", .textSize = textSize},
        Tooltip{.text = "Show flecs observers and systems (an entity's event handlers are its children)"})
      .observe<Toggled>([this](Toggled& toggled) {
        filter_.internals = toggled.on;
        refresh();
      });
  count_ = compose(makeLabel(options, "", textSize, ThemeColor::TextDim), Tooltip{.text = "Scene entities in the application"},
                   Interactive{});
  status_ = makeLabel(page, "", textSize, ThemeColor::Danger).add<Hidden>();
  status_.ensure<TextVisual>().wrap = true;
  // Sideways too: along an axis that does not scroll, its content's minimum would be its
  // own, and a long name would push it (clip and scrollbar with it) over the next pane.
  scroll_ = spawn(page, LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
                  LayoutItem{SizeRule::grow(), SizeRule::grow()}, ScrollContainer{.horizontal = true}, BoxVisual{},
                  Themed{.box = ThemeColor::Surface, .radius = ThemeRadius::Control});  // the tree's color below its rows
  tree_ = spawn(scroll_, TreeView{.expanded = keptExpanded_, .selection = {.mode = SelectionMode::Multiple}, .textSize = textSize, .draggable = true, .icons = entityIcons()},
                Tooltip{.text = "Drag an entity onto another to move it there (between two rows: beside it). Right "
                                "click for more, with the keys. Shift+click and " +
                                std::string{shortcutStyleOf(page.world()) == ShortcutStyle::Mac ? "Cmd" : "Ctrl"} + "+click select several."});
  const flecs::entity selected = state_.selected.current;
  reveal_ = selected.is_valid() && !templateHolding(selected).is_valid();
  expandRoots_ = keptExpanded_.empty();  // first opened: one level shown
}

void EntitiesPanel::keepExpanded() {
  if (tree_.is_alive()) {
    keptExpanded_ = filter_.text.empty() ? tree_.get<TreeView>().expanded : unfilteredExpanded_;
  }
}

void EntitiesPanel::close() {
  page_ = {};
  scroll_ = {};
  tree_ = {};
  status_ = {};
  count_ = {};
  filter_.text.clear();
}

// The tree's top entities: the application's root, its native windows and its UiTextures.
std::vector<flecs::entity> EntitiesPanel::roots() const {
  std::vector<flecs::entity> found{state_.appRoot};
  state_.appRoot.world().each([&found](flecs::entity window, const NativeWindow&) {
    if (window.parent().id() == 0) {
      found.push_back(window);
    }
  });
  state_.appRoot.world().each([&found](flecs::entity texture, const UiTexture&) {
    if (texture.parent().id() == 0) {
      found.push_back(texture);
    }
  });
  return found;
}

void EntitiesPanel::setFilterText(const std::string& text) {
  if (text == filter_.text || !tree_.is_alive()) {
    return;
  }
  TreeView& view = tree_.ensure<TreeView>();
  if (filter_.text.empty()) {
    unfilteredExpanded_ = view.expanded;  // given back when the filter is cleared
  }
  filter_.text = text;
  if (text.empty()) {
    view.expanded = unfilteredExpanded_;
    reveal_ = state_.selection().is_valid();  // what was found stays in sight
  }
  tree_.modified<TreeView>();
  expandMatches_ = !text.empty();
  refresh();
}

void EntitiesPanel::showCount() const {
  setText(count_, std::to_string(state_.appRoot.world().count<Transform2D>()) + " entities");
}

void EntitiesPanel::say(const std::string& text) const {
  if (status_.is_alive()) {
    setText(status_, text);
    setShown(status_, !text.empty());
  }
}

void EntitiesPanel::refresh() {
  if (!tree_.is_alive() || !state_.appRoot.is_alive()) {
    return;
  }
  PLUM_ZONE_SCOPED_N("Inspector entity tree");
  showCount();
  const std::vector<flecs::entity> tops = roots();
  const TreeView& view = tree_.get<TreeView>();
  std::vector<std::uint64_t> expanded = view.expanded;
  std::erase_if(state_.selected.others, [](flecs::entity e) { return !e.is_alive(); });
  if (!state_.selected.current.is_alive()) {
    state_.selected = Selection::of(state_.selected.others);
    reveal_ = false;
  }
  if (expandRoots_) {
    expandRoots_ = false;
    for (const flecs::entity top : tops) {
      expanded.push_back(top.id());
    }
  }
  if (reveal_) {  // selected from code: open the ancestors
    for (const flecs::entity selected : state_.selected.all()) {
      for (flecs::entity e = selected.parent(); e.id() != 0; e = e.parent()) {
        if (!std::ranges::contains(expanded, e.id())) {
          expanded.push_back(e.id());
        }
      }
    }
    reveal_ = false;
  }
  std::vector<TreeItem> items = entityTreeItems(tops, expanded, filter_);
  if (expandMatches_) {  // a new filter text: open everything that leads to a match
    expandMatches_ = false;
    expanded.clear();
    for (std::size_t i = 0; i + 1 < items.size(); ++i) {
      if (items[i + 1].depth > items[i].depth) {
        expanded.push_back(items[i].key);
      }
    }
  }
  std::optional<ItemSelection> selection = selectionToShow(view, state_.selected, tops, filter_);
  if (items != view.items || expanded != view.expanded || selection) {
    TreeView& changed = tree_.ensure<TreeView>();
    changed.items = std::move(items);
    changed.expanded = std::move(expanded);
    if (selection) {
      changed.selected = selection->current;
      changed.selection = std::move(*selection);
    }
    tree_.modified<TreeView>();
  }
}

}  // namespace plum::dev
