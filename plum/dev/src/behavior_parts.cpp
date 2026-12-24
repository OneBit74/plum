// SPDX-License-Identifier: MPL-2.0
// The parts behaviors ask for, in the detail panel (behavior_parts.hpp).
#include "behavior_parts.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>

#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/undo.hpp"
#include "plum/ecs/widgets.hpp"
#include "counted_step.hpp"
#include "field_access.hpp"
#include "field_editors.hpp"

namespace plum::dev {

namespace {

constexpr float kLabelWidth = 112.0F;  // as the fields' names above
constexpr const char* kByName = "by its name";

// The alias for `name` that counts (as behaviorPart() has it); empty: none.
std::string aliasFor(const Behaviors& behaviors, std::string_view name) {
  const auto at = std::ranges::find_if(behaviors.aliases, [&](const PartAlias& a) { return a.name == name && !a.part.empty(); });
  return at != behaviors.aliases.end() ? at->part : std::string{};
}

}  // namespace

BehaviorPartRows::BehaviorPartRows(UndoStack& history, int& writes, float textSize)
    : history_(history), writes_(writes), size_(textSize) {}

void BehaviorPartRows::reset(flecs::entity target, flecs::entity parent) {
  target_ = target;
  parent_ = parent;
  box_ = {};
  wanted_.clear();
  paths_.clear();
  rows_.clear();
}

void BehaviorPartRows::refresh() {
  if (!parent_.is_valid() || !parent_.is_alive() || !target_.is_alive() || !target_.has<Behaviors>()) {
    return;
  }
  const flecs::world app = target_.world();
  std::vector<Wanted> wanted;
  for (const std::string& behavior : target_.get<Behaviors>().names) {
    for (const BehaviorPart& part : behaviorParts(app, behavior)) {
      const auto known = std::ranges::find(wanted, part.name, &Wanted::name);
      if (known == wanted.end()) {
        wanted.push_back({.name = part.name, .optional = part.optional});
      } else {
        known->optional = known->optional && part.optional;  // one alias serves all behaviors
      }
    }
  }
  std::vector<std::string> paths = partPaths(target_);
  if (wanted != wanted_ || paths != paths_) {
    wanted_ = std::move(wanted);
    paths_ = std::move(paths);
    build();
  }
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    show(wanted_[i], rows_[i]);
  }
}

flecs::entity BehaviorPartRows::choice(std::string_view name) const {
  const auto at = std::ranges::find(wanted_, name, &Wanted::name);
  return at != wanted_.end() ? rows_[static_cast<std::size_t>(at - wanted_.begin())].list : flecs::entity{};
}

void BehaviorPartRows::build() {
  if (box_.is_valid() && box_.is_alive()) {
    box_.destruct();
  }
  rows_.clear();
  box_ = {};
  if (wanted_.empty()) {
    return;
  }
  box_ = spawn(parent_, LayoutContainer{.direction = LayoutDirection::Column, .gap = 4, .align = LayoutAlign::Stretch});
  makeLabel(box_, "Parts the behaviors ask for", size_, ThemeColor::TextDim);
  const flecs::entity_t component = target_.world().component<Behaviors>().id();
  for (const Wanted& wanted : wanted_) {
    const flecs::entity line =
        spawn(box_, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center});
    Row row;
    row.label = makeLabel(line, wanted.name + (wanted.optional ? " (optional)" : ""), size_, ThemeColor::Text);
    row.label.set<LayoutItem>({SizeRule::fixed(kLabelWidth), SizeRule::fit()});
    row.label.ensure<TextVisual>().wrap = true;
    std::ranges::copy_if(paths_, std::back_inserter(row.paths), [&](const std::string& path) { return path != wanted.name; });
    std::vector<std::string> options{kByName};
    options.insert(options.end(), row.paths.begin(), row.paths.end());
    row.list = spawn(line, Dropdown{.options = std::move(options), .textSize = size_, .maxVisible = 12},
                     LayoutItem{SizeRule::fixed(150), SizeRule::fit()}, FieldEditor{component, "aliases." + wanted.name},
                     Tooltip{.text = "The part the code gets for \"" + wanted.name +
                                     "\": the one of that name, or another (an alias). Only named parts are listed."});
    row.list.observe<SelectionChanged>([this, name = std::string{wanted.name}, offered = row.paths](SelectionChanged& changed) {
      const auto index = static_cast<std::size_t>(std::max(changed.index, 0));
      if (index <= offered.size()) {
        choose(name, index == 0 ? std::string{} : offered[index - 1]);
      }
    });
    rows_.push_back(std::move(row));
  }
}

void BehaviorPartRows::show(const Wanted& wanted, const Row& row) const {
  const std::string alias = aliasFor(target_.get<Behaviors>(), wanted.name);
  const auto at = std::ranges::find(row.paths, alias);
  int selected = at != row.paths.end() ? static_cast<int>(at - row.paths.begin()) + 1 : -1;
  if (alias.empty() || alias == wanted.name) {
    selected = 0;
  }
  const std::string gone = selected < 0 ? alias + " (missing)" : "";  // an alias for a part that is not there
  if (const Dropdown& list = row.list.get<Dropdown>(); list.selected != selected || list.placeholder != gone) {
    Dropdown& changed = row.list.ensure<Dropdown>();
    changed.selected = selected;
    changed.placeholder = gone;
    row.list.modified<Dropdown>();
  }
  const bool found = behaviorPart(target_, wanted.name).is_valid();
  const ThemeColor color = found ? ThemeColor::Text : wanted.optional ? ThemeColor::TextDim
                                                                      : ThemeColor::Danger;
  if (row.label.get<Themed>().text != color) {
    row.label.ensure<Themed>().text = color;
    row.label.modified<Themed>();
  }
}

void BehaviorPartRows::choose(const std::string& name, const std::string& path) {
  if (!target_.is_alive() || !target_.has<Behaviors>()) {
    return;
  }
  const flecs::world app = target_.world();
  std::vector<PartAlias> aliases = target_.get<Behaviors>().aliases;
  const auto at = std::ranges::find(aliases, name, &PartAlias::name);
  if (path.empty()) {
    std::erase_if(aliases, [&](const PartAlias& a) { return a.name == name; });
  } else if (at != aliases.end()) {
    at->part = path;
  } else {
    aliases.push_back({.name = name, .part = path});
  }
  std::string json;
  for (const PartAlias& a : aliases) {
    json += json.empty() ? "[" : ", ";
    json.append(R"({"name": )").append(jsonString(app, a.name)).append(R"(, "part": )").append(jsonString(app, a.part)).append("}");
  }
  json += json.empty() ? "[]" : "]";
  const flecs::entity component = app.component<Behaviors>();
  std::optional<std::string> before = readField(target_, component, "aliases");
  if (!before || !writeField(target_, component, "aliases", json)) {
    return;
  }
  ++writes_;
  std::optional<std::string> after = readField(target_, component, "aliases");
  if (after && *after != *before) {
    history_.push("Part for " + name,
                  counted<FieldChange>(writes_, target_, component, "aliases", std::move(*before), std::move(*after)), false);
  }
}

}  // namespace plum::dev
