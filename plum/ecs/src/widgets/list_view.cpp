// SPDX-License-Identifier: MPL-2.0
// ListView: the rows list_rows.cpp makes, in the list itself.
#include "plum/ecs/list_view.hpp"

#include <optional>

#include "access_kinds.hpp"
#include "list_rows.hpp"
#include "widget_parts.hpp"

#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/layout.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace {

std::optional<AccessDescription> describeList(flecs::entity list, AccessBuild& /*build*/) {
  const SelectionMode mode = list.get<ListView>().selection.mode;
  AccessDescription d = accessGroup(list, mode == SelectionMode::None ? AccessRole::List : AccessRole::ListBox);
  d.node.multiselectable = mode == SelectionMode::Multiple;
  d.node.setSize = static_cast<int>(listItemCount(list));
  return d;
}

std::optional<AccessDescription> describeListRow(flecs::entity e, AccessBuild& /*build*/) {
  const ListView* list = widgetOf<ListView>(e.parent());
  if (list == nullptr) {
    return std::nullopt;
  }
  const bool selectable = list->selection.mode != SelectionMode::None;
  AccessDescription d = accessLeaf(e, selectable ? AccessRole::ListBoxOption : AccessRole::ListItem, firstText(e));
  d.leaf = !holdsControls(e);
  if (e.has<Interactive>()) {
    d.node.actions.push_back(AccessAction::Click);
  }
  if (selectable) {
    d.node.selected = e.has<RowSelected>();
  }
  d.node.setPosition = static_cast<int>(e.get<ListRow>().index) + 1;
  d.node.setSize = static_cast<int>(listItemCount(e.parent()));
  return d;
}

}  // namespace

namespace detail {

void registerListView(const flecs::world& world) {
  registerWidget<ListView, ListViewReady>(world);
  registerListRows(world);
  addAccessKind(world, {.matches = isAccessKind<ListView>, .describe = describeList});
  addAccessKind(world, {.matches = isAccessKind<ListRow>, .describe = describeListRow});
}

void setUpListView(flecs::entity list) {
  if (!list.has<LayoutContainer>()) {
    list.set<LayoutContainer>({.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch});
  }
  list.add<ListViewReady>();
  setUpListRows(list, list);
  list.observe<TextInput>([](flecs::entity self, TextInput& input) { goToTyped(self, input); });
}

void updateListView(flecs::entity list) {
  const ListView& view = list.get<ListView>();
  (void)updateListRows(list, {.height = view.rowHeight, .fit = view.fitRows});
}

}  // namespace detail

}  // namespace plum
