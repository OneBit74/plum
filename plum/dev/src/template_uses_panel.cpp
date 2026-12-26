// SPDX-License-Identifier: MPL-2.0
// The lists of where a template is used (template_uses_panel.hpp).
#include "template_uses_panel.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "entity_tree.hpp"
#include "tree_edit.hpp"

namespace plum::dev {
namespace {

constexpr float kRowsShown = 10.0F;  // a longer list scrolls by itself
constexpr float kIndent = 14.0F;     // per level of variants

std::string counted(int count, const std::string& what) {
  return std::to_string(count) + " " + what + (count == 1 ? "" : "s");
}

}  // namespace

TemplateUsesPanel::TemplateUsesPanel(flecs::entity parent, float textSize, std::function<void(flecs::entity)> select,
                                     std::function<void()> pointOut)
    : size_(textSize), select_(std::move(select)), pointOut_(std::move(pointOut)) {
  root_ = spawn(parent, LayoutContainer{.direction = LayoutDirection::Column, .padding = {0, 0, 0, 6}, .gap = 6, .align = LayoutAlign::Stretch},
                Hidden{});
  for (const Kind kind : {Variants, Nested, Instances}) {
    build(kind);
  }
}

void TemplateUsesPanel::build(Kind kind) {
  List& list = lists_.at(kind);
  list.parts = makeFoldable(root_, "", size_, ThemeColor::Raised, folded_, kind);
  list.parts.header.observe<Click>([this](Click&) { ++folds_; });
  const float rowHeight = std::ceil(size_ * 1.5F) + 2.0F;
  list.area = spawn(list.parts.body, LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
                    LayoutItem{.height = SizeRule::fit(), .maxSize = {std::numeric_limits<float>::infinity(), rowHeight * kRowsShown}, .shrink = 0.0F},
                    ScrollContainer{});
  list.rows = spawn(list.area, ListView{.selection = {.mode = SelectionMode::Single}, .rowHeight = rowHeight});
  bindList(list.rows, list.uses, &TemplateUse::entity, [this, kind](flecs::entity parent, const State<TemplateUse>& use) {
    return makeRow(parent, kind, use.peek());
  });
  // The arrow keys only go through the list: the template stays selected.
  list.rows.observe<ListActivated>([this](ListActivated& row) { go(row.key); });
  if (kind == Instances) {
    list.rows.observe<ListSelectionChanged>([this](ListSelectionChanged&) { pointOut_(); });
    list.rows.set<Tooltip>({.text = "Click an instance to see it outlined in the application, with handles to change it "
                                    "there. Double click it, or press Enter, to show its details here."});
  }
}

flecs::entity TemplateUsesPanel::makeRow(flecs::entity parent, Kind kind, const TemplateUse& use) const {
  const auto [text, detail] = describe(kind, use);
  const flecs::entity row = spawn(
      parent, LayoutContainer{.direction = LayoutDirection::Row,
                              .padding = {6.0F + (kIndent * static_cast<float>(use.depth)), 1, 6, 1},
                              .gap = 10,
                              .align = LayoutAlign::Center});
  makeLabel(row, text, size_, ThemeColor::Text);
  makeLabel(row, detail, size_, ThemeColor::TextDim);
  if (kind == Instances) {
    row.observe<Click>([this](Click&) { pointOut_(); });  // also the one that is chosen already
  } else {
    row.observe<Click>([this](flecs::entity self, Click&) { go(self.get<ListRow>().key); });
  }
  return row;
}

std::pair<std::string, std::string> TemplateUsesPanel::describe(Kind kind, const TemplateUse& use) const {
  const flecs::entity entity = shown_.is_valid() ? shown_.world().get_alive(use.entity) : flecs::entity{};
  if (!entity.is_valid() || !entity.is_alive()) {
    return {};  // deleted since the last look
  }
  switch (kind) {
    case Variants:
      return {templateLabel(entity), counted(use.count, "instance")};
    case Nested: {
      const flecs::entity holder = templateHolding(entity);
      return {holder.is_valid() ? templateLabel(holder) : "", counted(use.count, "time")};
    }
    default: {
      const flecs::entity parent = entity.parent();
      return {entityLabel(entity), parent.is_valid() && parent.id() != 0 ? "in " + entityShortLabel(parent) : ""};
    }
  }
}

void TemplateUsesPanel::go(flecs::entity_t entity) const {
  if (select_ && shown_.is_valid() && shown_.world().is_alive(entity)) {
    select_(shown_.world().entity(entity));
  }
}

flecs::entity TemplateUsesPanel::pointedOut() const {
  const List& list = lists_.at(Instances);
  if (!shown_.is_valid() || !shown_.is_alive() || !isShown(list.rows)) {
    return {};
  }
  const std::vector<std::uint64_t>& chosen = list.rows.get<ListView>().selection.keys;
  const flecs::entity instance = chosen.empty() ? flecs::entity{} : shown_.world().get_alive(chosen.front());
  return isSetAside(instance) ? flecs::entity{} : instance;
}

void TemplateUsesPanel::refresh(flecs::entity entity) {
  const bool templ = entity.is_valid() && entity.is_alive() && entity.has<Template>();
  const flecs::entity before = shown_;
  shown_ = templ ? entity : flecs::entity{};
  if (shown_ != before) {
    for (const List& list : lists_) {  // another template: from the top, nothing chosen
      list.rows.ensure<ListView>().selection = {.mode = SelectionMode::Single};
      list.rows.modified<ListView>();
      list.area.set<ScrollState>({});
    }
  }
  if (templ) {
    show(Variants, variantUses(entity));
    show(Nested, nestedUses(entity));
    show(Instances, instanceUses(entity));
  }
  bool any = false;
  for (const List& list : lists_) {
    any = any || !list.uses.peek().empty();
  }
  setShown(root_, templ && any);
}

void TemplateUsesPanel::show(Kind kind, std::vector<TemplateUse> uses) {
  List& list = lists_.at(kind);
  constexpr std::array<const char*, KindCount> kTitles{"Variants", "Used in templates", "Instances"};
  setText(list.parts.title, std::string{kTitles.at(kind)} + " (" + std::to_string(uses.size()) + ")");
  setShown(list.parts.section, !uses.empty());
  list.uses.set(std::move(uses));  // the same ones wake nothing
  // Names and counts change while the rows stay.
  const std::vector<TemplateUse>& now = list.uses.peek();
  list.rows.children([&](flecs::entity row) {
    const ListRow* at = row.try_get<ListRow>();
    if (at == nullptr) {
      return;  // the space of rows out of view
    }
    const auto use = std::ranges::find(now, at->key, &TemplateUse::entity);
    if (use == now.end()) {
      return;  // goes in this update
    }
    const auto [text, detail] = describe(kind, *use);
    std::vector<flecs::entity> labels;
    row.children([&labels](flecs::entity child) {
      if (child.has<TextVisual>()) {
        labels.push_back(child);
      }
    });
    if (labels.size() == 2) {
      setText(labels[0], text);
      setText(labels[1], detail);
    }
    if (LayoutContainer& layout = row.ensure<LayoutContainer>();
        layout.padding.x != 6.0F + (kIndent * static_cast<float>(use->depth))) {
      layout.padding.x = 6.0F + (kIndent * static_cast<float>(use->depth));
      row.modified<LayoutContainer>();
    }
  });
}

}  // namespace plum::dev
