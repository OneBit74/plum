// The Inspector's detail panel (detail_panel.hpp): a section per component of the selected
// entity; its fields' rows are field_editors.cpp's.
#include "detail_panel.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <span>
#include <utility>

#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/undo.hpp"
#include "plum/ecs/widgets.hpp"
#include "counted_step.hpp"
#include "entity_tree.hpp"
#include "panel_parts.hpp"

namespace plum::dev {

struct DetailPanel::Section {
  flecs::entity component;  // the application's
  flecs::entity header;
  flecs::entity remove;
};

namespace {

constexpr std::string_view kFolded = "\xE2\x80\xBA";    // U+203A, as the tree view's arrows
constexpr std::string_view kUnfolded = "\xE2\x8C\x84";  // U+2304

// --- Undo steps ---

bool hasData(flecs::entity component) {
  const flecs::Component* info = component.try_get<flecs::Component>();
  return info != nullptr && info->size > 0;
}

void putComponent(flecs::entity entity, flecs::entity component, const std::optional<std::string>& value) {
  if (!entity.is_alive() || entity.has(component)) {
    return;
  }
  entity.add(component);
  if (value && !value->empty()) {
    (void)writeField(entity, component, "", *value);  // also counts as modified, lays out
    return;
  }
  if (hasData(component)) {
    entity.modified(component);
  }
  markLayoutDirty(entity);
}

void takeComponent(flecs::entity entity, flecs::entity component) {
  if (!entity.is_alive() || !entity.has(component)) {
    return;
  }
  entity.remove(component);
  markLayoutDirty(entity);
}

// A component added to (or removed from) an entity, with its value.
class ComponentPresence final : public UndoCommand {
 public:
  ComponentPresence(flecs::entity entity, flecs::entity component, bool added, std::optional<std::string> value)
      : entity_(entity), component_(component), added_(added), value_(std::move(value)) {}
  void undo() override { added_ ? takeComponent(entity_, component_) : putComponent(entity_, component_, value_); }
  void redo() override { added_ ? putComponent(entity_, component_, value_) : takeComponent(entity_, component_); }

 private:
  flecs::entity entity_;
  flecs::entity component_;
  bool added_;
  std::optional<std::string> value_;
};

std::string nameOf(flecs::entity component) { return component.name().c_str(); }

}  // namespace

// --- DetailPanel ---

DetailPanel::DetailPanel(flecs::entity parent, UndoStack& history, StructureEditor& editor, int& writes, float textSize,
                         std::function<void(flecs::entity)> select)
    : history_(history), editor_(editor), writes_(writes), size_(textSize), select_(std::move(select)), fields_(history, writes, textSize) {
  panel_ = spawn(parent, LayoutContainer{.direction = LayoutDirection::Column, .gap = 6, .align = LayoutAlign::Stretch},
                 LayoutItem{SizeRule::grow(), SizeRule::grow()});
  const flecs::entity top =
      spawn(panel_, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center});
  crumbs_ = spawn(top, LayoutContainer{.direction = LayoutDirection::Row, .gap = 2, .align = LayoutAlign::Center, .wrap = true},
                  LayoutItem{SizeRule::grow(), SizeRule::fit()});
  const ButtonStyle small{.textSize = size_, .padding = {10.0F, 3.0F, 10.0F, 3.0F}};
  undo_ = compose(makeButton(top, "Undo", small), Tooltip{.text = "Nothing to undo"});
  redo_ = compose(makeButton(top, "Redo", small), Tooltip{.text = "Nothing to redo"});
  undo_.observe<Click>([this](Click&) { history_.undo(); });
  redo_.observe<Click>([this](Click&) { history_.redo(); });
  title_ = makeLabel(panel_, "Nothing selected", size_, ThemeColor::Text);
  title_.ensure<TextVisual>().wrap = true;
  origin_ = spawn(panel_, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center},
                  Hidden{});
  originText_ = makeLabel(origin_, "", size_, ThemeColor::TextDim);
  originText_.set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
  originText_.ensure<TextVisual>().wrap = true;
  editTemplate_ = compose(makeButton(origin_, "Edit template", small),
                          Tooltip{.text = "Selects the template's entity: its changes reach every instance"});
  editTemplate_.observe<Click>([this](Click&) {
    if (const InstanceOf* of = target_.is_valid() && target_.is_alive() ? target_.try_get<InstanceOf>() : nullptr;
        of != nullptr && select_) {
      select_(target_.world().entity(of->node));
    }
  });
  revertAll_ = compose(makeButton(origin_, "Revert all", small),
                       Tooltip{.text = "Gives every field of this entity the template's value again"});
  revertAll_.observe<Click>([this](Click&) { revertAll(); });
  problems_ = makeLabel(panel_, "", size_, ThemeColor::Danger).add<Hidden>();
  problems_.ensure<TextVisual>().wrap = true;
  scroll_ = spawn(panel_,
                  LayoutContainer{.direction = LayoutDirection::Column, .padding = {6, 6, 6, 6}, .align = LayoutAlign::Stretch},
                  LayoutItem{SizeRule::grow(), SizeRule::grow()}, ScrollContainer{}, surface(ThemeColor::Surface, ThemeRadius::Control));
}

DetailPanel::~DetailPanel() {
  if (panel_.is_alive()) {
    panel_.destruct();
  }
}

void DetailPanel::show(flecs::entity entity) {
  if (entity == target_) {
    return;
  }
  target_ = entity;
  built_ = false;
  requestFrame(panel_.world());  // built before the Inspector's next update
}

void DetailPanel::refresh() {
  if (target_.is_valid() && !target_.is_alive()) {
    target_ = {};
    built_ = false;
  }
  const void* table = target_.is_valid() ? static_cast<const void*>(ecs_get_table(target_.world(), target_)) : nullptr;
  if (!built_ || table != targetTable_) {
    build();
  }
  if (target_.is_valid()) {
    setText(title_, entityLabel(target_));
  }
  buildCrumbs();
  showOrigin();
  fields_.refresh();
  const std::string undo = history_.canUndo().get() ? "Undo " + history_.undoLabel().get() : "Nothing to undo";
  const std::string redo = history_.canRedo().get() ? "Redo " + history_.redoLabel().get() : "Nothing to redo";
  if (undo_.get<Tooltip>().text != undo) {
    undo_.ensure<Tooltip>().text = undo;
  }
  if (redo_.get<Tooltip>().text != redo) {
    redo_.ensure<Tooltip>().text = redo;
  }
}

void DetailPanel::showOrigin() {
  const auto setShown = [](flecs::entity e, bool shown) {
    if (shown == e.has<Hidden>()) {
      shown ? e.remove<Hidden>() : e.add<Hidden>();
    }
  };
  const flecs::entity templ = templateHolding(target_);
  const flecs::entity from = target_.is_valid() ? templateOf(target_) : flecs::entity{};
  std::string text;
  std::string problems;
  if (templ.is_valid()) {
    const std::size_t count = applicationInstances(templ).size();
    text = "In template " + std::string{templ.name().c_str()} + ", " + std::to_string(count) +
           (count == 1 ? " instance" : " instances");
    for (const BehaviorProblem& problem : behaviorProblems(templ)) {
      problems += (problems.empty() ? "" : "\n") + problem.message;
    }
  }
  if (from.is_valid()) {
    text += (text.empty() ? "From template " : "; from template ") + std::string{from.name().c_str()};
  }
  setShown(origin_, !text.empty());
  setText(originText_, text);
  setShown(problems_, !problems.empty());
  setText(problems_, problems);
  setShown(editTemplate_, from.is_valid());
  bool any = false;
  for (const Mark& mark : marks_) {
    const bool own = from.is_valid() && isOverridden(target_, mark.component, mark.field);
    any = any || own;
    setShown(mark.revert, own);
    const ThemeColor color = own ? ThemeColor::Focus : ThemeColor::TextDim;
    if (mark.label.get<Themed>().text != color) {
      mark.label.ensure<Themed>().text = color;
      mark.label.modified<Themed>();
    }
  }
  setShown(revertAll_, any);
}

void DetailPanel::revertAll() {
  history_.beginGroup("Revert " + entityShortLabel(target_));
  for (const Mark& mark : marks_) {
    (void)editor_.revert(target_, mark.component, mark.field);
  }
  history_.endGroup();
}

flecs::entity DetailPanel::revertButton(flecs::entity component, std::string_view field) const {
  const auto at = std::ranges::find_if(marks_, [&](const Mark& m) { return m.component == component && m.field == field; });
  return at != marks_.end() ? at->revert : flecs::entity{};
}

flecs::entity DetailPanel::crumb(flecs::entity ancestor) const {
  for (const auto& [id, button] : crumbButtons_) {
    if (id == ancestor.id()) {
      return button;
    }
  }
  return {};
}

// The shown entity's ancestors from the top as buttons that select them, then the entity:
// rebuilt when the chain changes.
void DetailPanel::buildCrumbs() {
  std::vector<flecs::entity_t> chain;
  for (flecs::entity e = target_; e.id() != 0 && e.is_alive(); e = e.parent()) {
    chain.push_back(e.id());
    if (e.has<Template>()) {
      break;  // above it is only the scope that holds the templates
    }
  }
  std::ranges::reverse(chain);
  if (chain == crumbChain_) {
    return;
  }
  crumbChain_ = chain;
  crumbButtons_.clear();
  std::vector<flecs::entity> old;
  crumbs_.children([&old](flecs::entity c) { old.push_back(c); });
  for (const flecs::entity c : old) {
    c.destruct();
  }
  if (chain.empty()) {
    return;
  }
  const flecs::world app = target_.world();
  for (std::size_t i = 0; i < chain.size(); ++i) {
    const flecs::entity e = app.entity(chain[i]);
    if (i + 1 == chain.size()) {
      makeLabel(crumbs_, entityShortLabel(e), size_, ThemeColor::Text);
      break;
    }
    const flecs::entity button =
        compose(makeButton(crumbs_, entityShortLabel(e), {.role = ThemeColor::Surface, .textSize = size_, .padding = {4, 1, 4, 1}}),
                Tooltip{.text = entityLabel(e)});
    button.observe<Click>([this, e](Click&) {
      if (select_) {
        select_(e);
      }
    });
    crumbButtons_.emplace_back(e.id(), button);
    makeLabel(crumbs_, "\xE2\x80\xBA", size_, ThemeColor::TextDim);  // U+203A
  }
}

flecs::entity DetailPanel::sectionHeader(flecs::entity component) const {
  for (const std::unique_ptr<Section>& section : sections_) {
    if (section->component == component) {
      return section->header;
    }
  }
  return {};
}

flecs::entity DetailPanel::removeButton(flecs::entity component) const {
  for (const std::unique_ptr<Section>& section : sections_) {
    if (section->component == component) {
      return section->remove;
    }
  }
  return {};
}

void DetailPanel::build() {
  if (content_.is_alive()) {
    content_.destruct();
  }
  fields_.reset(target_);
  sections_.clear();
  marks_.clear();
  add_ = {};
  addable_.clear();
  built_ = true;
  content_ = spawn(scroll_, LayoutContainer{.direction = LayoutDirection::Column, .gap = 6, .align = LayoutAlign::Stretch});
  if (!target_.is_valid()) {
    targetTable_ = nullptr;
    setText(title_, "Nothing selected");
    makeLabel(content_, "Select an entity in the tree to see its components.", size_, ThemeColor::TextDim)
        .ensure<TextVisual>()
        .wrap = true;
    return;
  }
  const flecs::world app = target_.world();
  targetTable_ = ecs_get_table(app, target_);
  // Its components (pairs such as ChildOf and the name are the tree's business): what the
  // application sets first, then what the engine computes, then components nobody
  // described; by name within each. Internal ones are only counted.
  std::vector<flecs::entity> components;
  int internal = 0;
  target_.each([&](flecs::id id) {
    if (id.is_pair() || id.is_wildcard()) {
      return;
    }
    const flecs::entity component = id.entity();
    const std::string path = component.path(".", "").c_str();
    const bool flecsOwn = path.starts_with("flecs.") && !componentRole(component);  // OrderedChildren...
    if (componentRole(component) == ComponentRole::Internal || flecsOwn) {
      ++internal;
    } else {
      components.push_back(component);
    }
  });
  const auto rank = [](flecs::entity c) {
    const std::optional<ComponentRole> role = componentRole(c);
    return !role ? 2 : role == ComponentRole::Editable ? 0 : 1;
  };
  std::ranges::sort(components, [&](flecs::entity a, flecs::entity b) {
    return std::pair{rank(a), nameOf(a)} < std::pair{rank(b), nameOf(b)};
  });
  for (const flecs::entity component : components) {
    addSection(component);
  }
  if (internal > 0) {
    makeLabel(content_, "+ " + std::to_string(internal) + " internal component" + (internal == 1 ? "" : "s"), size_,
              ThemeColor::TextDim);
  }
  // What can be added: the described components the application sets, by what they are
  // for (the engine's groups in their order, then the application's by name, then those
  // without a group), by name within a group.
  struct Addable {
    std::size_t rank;
    std::string group;
    std::string name;
    flecs::entity_t id;
    auto operator<=>(const Addable&) const = default;
  };
  const std::span<const std::string_view> engineGroups = engineComponentGroups();
  std::vector<Addable> addable;
  app.each([&](flecs::entity component, const Reflection& reflection) {
    if (reflection.role != ComponentRole::Editable || target_.has(component) ||
        component == app.component<Theme>()) {  // the world's (the Theme panel), not an entity's
      return;
    }
    const auto engine = std::ranges::find(engineGroups, reflection.group);
    const bool none = reflection.group.empty();
    const std::size_t place = none ? engineGroups.size() + 1
                             : engine != engineGroups.end()
                                 ? static_cast<std::size_t>(engine - engineGroups.begin())
                                 : engineGroups.size();
    addable.push_back({place, none ? "Application" : reflection.group, nameOf(component), component.id()});
  });
  std::ranges::sort(addable);
  std::vector<std::string> names;
  std::vector<DropdownGroup> groups;
  for (const Addable& entry : addable) {
    if (groups.empty() || groups.back().label != entry.group) {
      groups.push_back({.label = entry.group, .first = static_cast<int>(names.size())});
    }
    names.push_back(entry.name);
    addable_.push_back(entry.id);
  }
  add_ = spawn(content_,
               Dropdown{.options = std::move(names), .groups = std::move(groups), .placeholder = "Add component",
                        .size = size_, .maxVisible = 12},
               LayoutItem{SizeRule::fixed(190), SizeRule::fit()});
  add_.observe<SelectionChanged>([this](SelectionChanged& changed) {
    if (changed.index >= 0 && static_cast<std::size_t>(changed.index) < addable_.size()) {
      addComponent(target_.world().entity(addable_[static_cast<std::size_t>(changed.index)]));
    }
  });
}

void DetailPanel::addSection(flecs::entity component) {
  const std::optional<ComponentRole> role = componentRole(component);
  const flecs::entity section =
      spawn(content_, LayoutContainer{.direction = LayoutDirection::Column, .gap = 3, .align = LayoutAlign::Stretch});
  const flecs::entity header = spawn(
      section,
      LayoutContainer{.direction = LayoutDirection::Row, .padding = {6, 3, 4, 3}, .gap = 6, .align = LayoutAlign::Center},
      BoxVisual{}, Themed{.box = ThemeColor::Raised, .interactive = true, .radius = ThemeRadius::Control}, Interactive{});
  const bool folded = folded_.contains(component.id());
  const flecs::entity arrow = makeLabel(header, std::string{folded ? kFolded : kUnfolded}, size_, ThemeColor::TextDim);
  arrow.set<LayoutItem>({SizeRule::fixed(std::round(size_)), SizeRule::fit()});
  makeLabel(header, nameOf(component), size_, ThemeColor::Text).set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
  if (role == ComponentRole::Computed) {
    makeLabel(header, "computed", size_, ThemeColor::TextDim);
  } else if (role == ComponentRole::Editable && templateOf(target_).is_valid() &&
             !target_.world().entity(target_.get<InstanceOf>().node).has(component)) {
    makeLabel(header, "added here", size_, ThemeColor::Focus);  // the template has none
  } else if (!role) {
    makeLabel(header, "not described", size_, ThemeColor::TextDim);
  }
  flecs::entity remove;
  if (role == ComponentRole::Editable) {
    remove = compose(makeButton(header, "×", {.role = ThemeColor::Raised, .textSize = size_, .padding = {6, 0, 6, 0}}),
                     Tooltip{.text = "Remove " + nameOf(component)});
    remove.observe<Click>([this, component](Click& click) {
      click.handled = true;
      removeComponent(component);
    });
  }
  sections_.push_back(std::make_unique<Section>(Section{.component = component, .header = header, .remove = remove}));

  const flecs::entity body = spawn(
      section, LayoutContainer{.direction = LayoutDirection::Column, .padding = {6, 0, 0, 4}, .gap = 3, .align = LayoutAlign::Stretch});
  if (folded) {
    body.add<Hidden>();
  }
  header.observe<Click>([this, component, body, arrow](Click& click) {
    if (click.handled) {
      return;
    }
    click.handled = true;
    const bool fold = !folded_.contains(component.id());
    if (fold) {
      folded_.insert(component.id());
      body.add<Hidden>();
    } else {
      folded_.erase(component.id());
      body.remove<Hidden>();
    }
    setText(arrow, std::string{fold ? kFolded : kUnfolded});
  });

  const std::vector<FieldInfo> fields = fieldsOf(component);
  if (!role) {
    const flecs::Component* info = component.try_get<flecs::Component>();
    makeLabel(body, info != nullptr && info->size > 0 ? std::to_string(info->size) + " bytes" : "a tag", size_,
              ThemeColor::TextDim);
    return;
  }
  for (const FieldInfo& field : fields) {
    const FieldAccess access{.component = component, .field = field.name, .optionalOf = 0, .member = {}, .presence = false};
    if (role == ComponentRole::Editable) {
      const flecs::entity row = fields_.add(body, access, field.name, field.type, component);
      if (!templateOf(target_).is_valid()) {
        continue;
      }
      // An instance's own values stand out, with a button that gives them up.
      flecs::entity label;
      row.children([&](flecs::entity child) { label = label.is_valid() ? label : child; });
      const flecs::entity revert =
          compose(makeButton(row, "Revert", {.textSize = size_, .padding = {5, 1, 5, 1}}), Hidden{},
                  Tooltip{.text = "This instance has a value of its own; give it the template's again"});
      revert.observe<Click>([this, component, name = field.name](Click&) { (void)editor_.revert(target_, component, name); });
      marks_.push_back({.component = component, .field = field.name, .label = label, .revert = revert});
    } else if (component == component.world().component<WorldTransform2D>() && field.name == "matrix") {
      fields_.addTransformParts(body, access);
    } else {
      fields_.addReadOnly(body, access, field.name, field.type, component);
    }
  }
  if (fields.empty()) {
    body.add<Hidden>();  // a tag: nothing to show below its header
  }
}

void DetailPanel::addComponent(flecs::entity component) {
  if (!target_.is_alive() || target_.has(component)) {
    return;
  }
  putComponent(target_, component, std::nullopt);
  ++writes_;
  history_.push("Add " + nameOf(component),
                std::make_unique<Counted>(
                    std::make_unique<ComponentPresence>(target_, component, true, readField(target_, component, "")), writes_));
}

void DetailPanel::removeComponent(flecs::entity component) {
  if (!target_.is_alive() || !target_.has(component)) {
    return;
  }
  std::optional<std::string> value = readField(target_, component, "");
  takeComponent(target_, component);
  ++writes_;
  history_.push("Remove " + nameOf(component),
                std::make_unique<Counted>(std::make_unique<ComponentPresence>(target_, component, false, std::move(value)),
                                          writes_));
}

}  // namespace plum::dev
