// SPDX-License-Identifier: MPL-2.0
// The Inspector's detail panel (detail_panel.hpp): a section per component of the selected
// entity, those the engine computes inside one of their own, and one for its tags; the
// fields' rows are field_editors.cpp's.
#include "detail_panel.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <span>
#include <utility>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/undo.hpp"
#include "plum/ecs/widgets.hpp"
#include "counted_step.hpp"
#include "describe.hpp"
#include "entity_tree.hpp"
#include "entity_tree_walk.hpp"
#include "field_overrides.hpp"
#include "panel_parts.hpp"
#include "template_apply.hpp"
#include "template_nodes.hpp"
#include "template_saving.hpp"

namespace plum::dev {

struct DetailPanel::Section {
  flecs::entity component;  // the application's
  flecs::entity header;     // invalid: a tag
  flecs::entity remove;
};

namespace {

// folded_'s keys of the sections that are no component's (no entity has these ids).
constexpr flecs::entity_t kTagsKey = 0;
constexpr flecs::entity_t kComputedKey = ~flecs::entity_t{0};
constexpr flecs::entity_t kChangesKey = kComputedKey - 1;

constexpr float kLookEvery = 0.5F;  // seconds between looks at the template and what is done differently

bool hasData(flecs::entity component) {
  const flecs::Component* info = component.try_get<flecs::Component>();
  return info != nullptr && info->size > 0;
}

// An entity without a name can be a tag too: its index then.
std::string nameOf(flecs::entity component) {
  const std::string name = component.name().c_str();
  return name.empty() ? "#" + std::to_string(static_cast<std::uint32_t>(component.id())) : name;
}

}  // namespace

namespace {

// The value a change gave a field; empty for the other kinds of changes.
PresentedValue valueOf(const TemplateChange& change) {
  return change.kind == TemplateChange::Kind::Field
             ? presentField(change.component, change.field, readField(change.entity, change.component, change.field).value_or(""))
             : PresentedValue{};
}

}  // namespace

// --- DetailPanel ---

DetailPanel::DetailPanel(flecs::entity parent, UndoStack& history, SelectionTrail* trail, StructureEditor& editor, int& writes, float textSize,
                         DetailActions actions)
    : history_(history), trail_(trail), editor_(editor), writes_(writes), size_(textSize), actions_(std::move(actions)), fields_(history, writes, textSize), parts_(history, writes, textSize) {
  panel_ = spawn(parent, LayoutContainer{.direction = LayoutDirection::Column, .gap = 6, .align = LayoutAlign::Stretch},
                 LayoutItem{SizeRule::grow(), SizeRule::grow()});
  const flecs::entity top =
      spawn(panel_, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center});
  const ButtonStyle small{.textSize = size_, .padding = {10.0F, 3.0F, 10.0F, 3.0F}};
  if (trail_ != nullptr) {
    back_ = compose(makeButton(top, "\u2190", small), Tooltip{}, Accessible{.name = "Back"});
    forward_ = compose(makeButton(top, "\u2192", small), Tooltip{}, Accessible{.name = "Forward"});
    back_.observe<Click>([this](Click&) {
      if (const Selection to = trail_->goBack(shownAll()); to.is_valid()) {
        actions_.select(to);
      }
    });
    forward_.observe<Click>([this](Click&) {
      if (const Selection to = trail_->goForward(shownAll()); to.is_valid()) {
        actions_.select(to);
      }
    });
  }
  // One line that scrolls sideways: a deep entity's would push the fields down otherwise.
  crumbs_ = spawn(top, LayoutContainer{.direction = LayoutDirection::Row, .gap = 2, .align = LayoutAlign::Center},
                  LayoutItem{SizeRule::grow(), SizeRule::fit()},
                  ScrollContainer{.vertical = false, .horizontal = true, .showScrollbars = false});
  const flecs::entity heading =
      spawn(panel_, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center});
  title_ = compose(makeLabel(heading, "Nothing selected", size_, ThemeColor::Text), LayoutItem{SizeRule::grow(), SizeRule::fit()});
  pin_ = makePinButton(heading, actions_.pin, size_);
  title_.ensure<TextVisual>().wrap = true;
  origin_ = spawn(panel_, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center, .wrap = true},
                  Hidden{});
  originText_ = makeLabel(origin_, "", size_, ThemeColor::TextDim);
  originText_.set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
  originText_.ensure<TextVisual>().wrap = true;
  // Together: they go below the text where they do not fit beside it.
  const flecs::entity buttons = spawn(
      origin_, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center, .wrap = true});
  editTemplate_ = compose(makeButton(buttons, "Edit template", small),
                          Tooltip{.text = "Selects the template's entity: its changes reach every instance"});
  editTemplate_.observe<Click>([this](Click&) {
    if (const InstanceOf* of = target_.is_valid() && target_.is_alive() ? target_.try_get<InstanceOf>() : nullptr;
        of != nullptr) {
      actions_.select(target_.world().entity(of->node));
    }
  });
  revertAll_ = compose(makeButton(buttons, "Revert all", small),
                       Tooltip{.text = "Gives every field of this entity the template's value again"});
  revertAll_.observe<Click>([this](Click&) { revertAll(); });
  applyAll_ = compose(makeButton(buttons, "Apply all", small),
                      Tooltip{.text = "Gives the template every value this entity has of its own; the other instances follow"});
  applyAll_.observe<Click>([this](Click&) { applyAll(); });
  ButtonStyle accent = small;
  accent.role = ThemeColor::Accent;
  save_ = compose(makeButton(buttons, "Save", accent), Hidden{}, Tooltip{});
  save_.observe<Click>([this](Click&) { save(false); });
  saveAnyway_ = compose(makeButton(buttons, "Save anyway", small), Hidden{},
                        Tooltip{.text = "Writes the file although the things named below are lost"});
  saveAnyway_.observe<Click>([this](Click&) { save(true); });
  nameParts_ = compose(makeButton(buttons, "Name parts", accent), Hidden{}, Tooltip{.text = kNamePartsTip});
  nameParts_.observe<Click>([this](Click&) { nameAndSave(); });
  notice_ = makeLabel(panel_, "", size_, ThemeColor::Danger).add<Hidden>();
  notice_.ensure<TextVisual>().wrap = true;
  problems_ = makeLabel(panel_, "", size_, ThemeColor::Danger).add<Hidden>();
  problems_.ensure<TextVisual>().wrap = true;
  scroll_ = spawn(panel_,
                  LayoutContainer{.direction = LayoutDirection::Column, .padding = {6, 6, 6, 6}, .align = LayoutAlign::Stretch},
                  LayoutItem{SizeRule::grow(), SizeRule::grow()}, ScrollContainer{}, surface(ThemeColor::Surface, ThemeRadius::Control));
  changes_ = spawn(scroll_, LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch}, Hidden{});
  uses_ = std::make_unique<TemplateUsesPanel>(scroll_, size_, actions_.select, [this] { actions_.pointOut(this); });
}

DetailPanel::~DetailPanel() {
  if (panel_.is_alive()) {
    panel_.destruct();
  }
}

void DetailPanel::show(const Selection& selection) {
  if (selection.current == target_ && selection.others == others_) {
    return;
  }
  target_ = selection.current;
  others_ = selection.others;
  built_ = false;
  notify("", ThemeColor::Danger);
  setShown(saveAnyway_, false);
  setShown(nameParts_, false);
  requestFrame(panel_.world());  // built before the Inspector's next update
}

bool DetailPanel::allHave(flecs::id component) const {
  return target_.has(component) && std::ranges::all_of(others_, [&](flecs::entity e) { return e.has(component); });
}

bool DetailPanel::componentsChanged() {
  std::vector<const void*> tables;
  if (target_.is_valid()) {
    tables.reserve(1 + others_.size());
    tables.push_back(ecs_get_table(target_.world(), target_));
    for (const flecs::entity other : others_) {
      tables.push_back(ecs_get_table(other.world(), other));
    }
  }
  if (tables == tables_ && built_) {
    return false;
  }
  tables_ = std::move(tables);
  if (!several()) {
    common_.clear();
    return true;
  }
  // One of many gets and loses tags all the time (Hovered): that changes the sections only when
  // all of them have it.
  std::vector<flecs::id_t> common;
  target_.each([&](flecs::id id) {
    if (!id.is_pair() && !id.is_wildcard() && allHave(id)) {
      common.push_back(id.raw_id());
    }
  });
  return std::exchange(common_, common) != common || !built_;
}

void DetailPanel::refresh(double seconds) {
  std::erase_if(others_, [this](flecs::entity e) { return !e.is_alive() && (built_ = false, true); });
  if (target_.is_valid() && !target_.is_alive()) {
    target_ = {};
    others_.clear();
    built_ = false;
  }
  if (componentsChanged()) {
    build();
  }
  if (target_.is_valid()) {
    lastTitle_ = several() ? std::to_string(1 + others_.size()) + " entities selected" : entityLabel(target_);
    setText(title_, lastTitle_);
  }
  setShown(pin_, (actions_.pin.pinned || target_.is_valid()) && !several());
  buildCrumbs();
  showTrail();
  holdScroll();
  // Comparing an instance with its template reads every field: after an edit, else now and then.
  const bool look = target_ != lookedFor_ || writes_ != lookedAfter_ || seconds < lookedAt_ || seconds - lookedAt_ >= kLookEvery;
  if (look) {
    lookedFor_ = target_;
    lookedAfter_ = writes_;
    lookedAt_ = seconds;
    showOrigin();
    refreshChanges();
    uses_->refresh(several() ? flecs::entity{} : target_);
    parts_.refresh();
  } else if (several()) {  // what the application changed since is compared then
    requestFrame(panel_.world(), static_cast<float>(lookedAt_ + kLookEvery - seconds));
  }
  fields_.refresh(look);
  showOverrides();
}

namespace {

// Dims a field's values, not the buttons beside them.
void dimValues(flecs::entity e, bool dim) {
  e.children([&](flecs::entity child) {
    if (child.has<Button>() || child.has<MemberLetter>()) {
      return;
    }
    if (const TextField* field = child.try_get<TextField>(); field != nullptr) {
      const std::optional<glm::vec4> color = dim ? std::optional{themeOf(child.world())[ThemeColor::TextDim]} : std::nullopt;
      if (field->color != color) {
        child.ensure<TextField>().color = color;
        child.modified<TextField>();
      }
    } else if (child.has<TextVisual>() && child.has<Themed>()) {
      if (const ThemeColor color = dim ? ThemeColor::TextDim : ThemeColor::Text; child.get<Themed>().text != color) {
        child.ensure<Themed>().text = color;
        child.modified<Themed>();
      }
    }
    dimValues(child, dim);
  });
}

}  // namespace

void DetailPanel::showOverrides() {
  for (Overridable& field : overridable_) {
    const std::optional<FieldOverride> other = overrideOf(target_, field.component, field.field);
    if (!other && !field.note.is_valid()) {
      continue;
    }
    if (!field.note.is_valid()) {
      field.note = compose(makeButton(field.row, "", {.role = ThemeColor::Surface, .textSize = size_, .padding = {4, 1, 4, 1}}),
                           Tooltip{});
      field.note.ensure<LayoutContainer>().gap = 6;
      field.text = makeLabel(field.note, "", size_, ThemeColor::Text);
      field.swatch = makeSwatch(field.note);
      field.note.observe<Click>([this, component = field.component, name = field.field](Click& click) {
        click.handled = true;
        const auto at = std::ranges::find_if(overridable_, [&](const Overridable& o) { return o.component == component && o.field == name; });
        if (at != overridable_.end()) {
          goToSection(at->by);
        }
      });
    }
    setShown(field.note, other.has_value());
    dimValues(field.row, other.has_value());
    if (!other) {
      continue;
    }
    field.by = other->component;
    setText(field.text, "\u2192 " + other->text);
    setShown(field.swatch, other->color.has_value());
    if (other->color) {
      setSwatchColor(field.swatch, *other->color);
    }
    const std::string tip = "The value here has no effect: " + nameOf(field.by) + " decides. Click to go there";
    if (field.note.get<Tooltip>().text != tip) {
      field.note.ensure<Tooltip>().text = tip;
    }
  }
}

flecs::entity DetailPanel::overrideNote(flecs::entity component, std::string_view field) const {
  const auto at = std::ranges::find_if(overridable_, [&](const Overridable& o) { return o.component == component && o.field == field; });
  return at != overridable_.end() && at->note.is_valid() && !at->note.has<Hidden>() ? at->note : flecs::entity{};
}

// Unfolds the section of `component` and scrolls to it.
void DetailPanel::goToSection(flecs::entity component) {
  const flecs::entity header = sectionHeader(component);
  if (!header.is_valid()) {
    return;
  }
  if (componentRole(component) == ComponentRole::Computed && folded_.contains(kComputedKey) && computedHeader_.is_alive()) {
    computedHeader_.emit<Click>({});
  }
  if (folded_.contains(component.id())) {
    header.emit<Click>({});
  }
  scrollIntoView(header.parent());  // the whole section
}

void DetailPanel::showTrail() {
  if (trail_ == nullptr) {
    return;
  }
  const auto show = [this](flecs::entity button, const Selection& to, const std::string& way, Key key) {
    const std::string what = to.several()    ? std::to_string(to.size()) + " entities"
                             : to.is_valid() ? entityLabel(to.current)
                                             : "";
    const std::string tip = to.is_valid() ? way + " to " + what + " (" +
                                                shortcutText({.key = key}, shortcutStyleOf(panel_.world())) + ")"
                                          : "Nothing to go " + (way == "Back" ? std::string{"back"} : "forward") + " to";
    setTip(button, tip);
    setAvailable(button, to.is_valid());
  };
  show(back_, trail_->previous(shownAll()), "Back", Key::LeftBracket);
  show(forward_, trail_->next(shownAll()), "Forward", Key::RightBracket);
}

void DetailPanel::showOrigin() {
  const auto setShown = [](flecs::entity e, bool shown) {
    if (shown == e.has<Hidden>()) {
      shown ? e.remove<Hidden>() : e.add<Hidden>();
    }
  };
  if (several()) {
    showSeveral();
    return;
  }
  const flecs::entity templ = templateHolding(target_);
  const flecs::entity from = target_.is_valid() ? templateOf(target_) : flecs::entity{};
  std::string text;
  std::string problems;
  if (templ.is_valid()) {
    const std::size_t count = applicationInstances(templ).size();
    const flecs::entity base = baseOf(templ);
    const std::size_t variants = variantUses(templ).size();  // as many as the list below has
    text = "In template " + std::string{templ.name().c_str()} + ", " +
           (base.is_valid() ? "a variant of " + std::string{base.name().c_str()} + ", " : "") + std::to_string(count) +
           (count == 1 ? " instance" : " instances") +
           (variants == 0 ? "" : ", " + std::to_string(variants) + (variants == 1 ? " variant" : " variants"));
    for (const BehaviorProblem& problem : behaviorProblems(templ)) {
      problems += (problems.empty() ? "" : "\n") + problem.message;
    }
  }
  const bool fromBase = templ.is_valid() && from.is_valid() && baseOf(templ) == from;
  if (from.is_valid() && !fromBase) {
    text += (text.empty() ? "From template " : "; from template ") + std::string{from.name().c_str()};
  }
  const flecs::entity saved = savedTemplate();
  const bool unsaved = saved.is_valid() && hasUnsavedChanges(saved);
  if (unsaved) {
    text += ", unsaved";
    setTip(save_, "Writes the template " + std::string{saved.name().c_str()} + " to its file");
  }
  setShown(save_, unsaved);
  if (!unsaved) {
    setShown(saveAnyway_, false);
    setShown(nameParts_, false);
  }
  setShown(origin_, !text.empty());
  setText(originText_, text);
  setShown(problems_, !problems.empty());
  setText(problems_, problems);
  setShown(editTemplate_, from.is_valid());
  setText(editTemplate_.get<Button>().label, fromBase ? "Edit base" : "Edit template");
  bool any = false;
  for (const Mark& mark : marks_) {
    const bool own = from.is_valid() && isOverridden(target_, mark.component, mark.field);
    any = any || own;
    setShown(mark.revert, own);
    setShown(mark.apply, own);
    if (own) {
      const TemplateChange change{.entity = target_, .component = mark.component, .field = mark.field};
      showApplicable(mark.apply, change, applyProblem(change));
    }
    const ThemeColor color = own ? ThemeColor::Focus : ThemeColor::TextDim;
    if (mark.label.get<Themed>().text != color) {
      mark.label.ensure<Themed>().text = color;
      mark.label.modified<Themed>();
    }
  }
  // The list of changes has a button for a whole instance.
  setShown(revertAll_, any && instanceRoot(target_) != target_);
  setShown(applyAll_, any && instanceRoot(target_) != target_);
}

void DetailPanel::showSeveral() {
  const auto inTemplate = [](flecs::entity e) { return templateHolding(e).is_valid() || templateOf(e).is_valid(); };
  setText(originText_, std::string{"The components all of them have; \xE2\x80\x93 where their values differ. A change is for all."} +
                           (inTemplate(target_) || std::ranges::any_of(others_, inTemplate)
                                ? " Select one alone to see what it does differently from its template."
                                : ""));
  setShown(origin_, true);
  for (const flecs::entity one : {editTemplate_, revertAll_, applyAll_, save_, saveAnyway_, nameParts_, problems_}) {
    setShown(one, false);
  }
}

flecs::entity DetailPanel::savedTemplate() const {
  if (!target_.is_valid() || !target_.is_alive()) {
    return {};
  }
  const flecs::entity templ = templateHolding(target_);
  return templ.is_valid() ? templ : templateOf(target_);
}

void DetailPanel::save(bool force) {
  const flecs::entity templ = savedTemplate();
  if (!templ.is_valid()) {
    return;
  }
  showSaved(saveAndReport(templ, force));
}

void DetailPanel::nameAndSave() {
  if (const flecs::entity templ = savedTemplate(); templ.is_valid()) {
    showSaved(dev::nameAndSave(editor_, templ, unnamed_));
  }
}

void DetailPanel::showSaved(const SaveReport& report) {
  const bool done = report.status == SaveStatus::Saved || report.status == SaveStatus::Unchanged;
  notify(report.text, done ? ThemeColor::TextDim : ThemeColor::Danger);
  setShown(saveAnyway_, report.status == SaveStatus::Refused);
  unnamed_ = report.unnamed;
  setShown(nameParts_, !unnamed_.empty());
  ++writes_;  // every panel looks again what is unsaved
}

void DetailPanel::notify(const std::string& text, ThemeColor color) {
  setText(notice_, text);
  setShown(notice_, !text.empty());
  if (notice_.get<Themed>().text != color) {
    notice_.ensure<Themed>().text = color;
    notice_.modified<Themed>();
  }
}

flecs::entity DetailPanel::editor(flecs::entity component, std::string_view path) const {
  const flecs::entity found = fields_.editor(component, path);
  constexpr std::string_view kAliases = "aliases.";
  if (found.is_valid() || !path.starts_with(kAliases) || component != component.world().component<Behaviors>()) {
    return found;
  }
  return parts_.choice(path.substr(kAliases.size()));
}

void DetailPanel::showApplicable(flecs::entity button, const TemplateChange& change, const std::string& problem) const {
  const flecs::entity templ =
      templateOf(change.kind == TemplateChange::Kind::EntityAdded ? change.entity.parent() : change.entity);
  std::string tip;
  if (!problem.empty()) {
    tip = "Cannot be applied: " + problem;
  } else if (templ.is_valid()) {
    const std::string name = templ.name().c_str();
    tip = "Changes the template " + name + " like this: every instance without a value of its own follows";
    if (!templ.has<TemplateSource>()) {
      tip += ". " + name + " has no file: save it in the Templates tab, or change the code that makes it, to keep it";
    }
  }
  if (button.get<Tooltip>().text != tip) {
    button.ensure<Tooltip>().text = tip;
  }
  const flecs::entity label = button.get<Button>().label;
  if (const ThemeColor color = problem.empty() ? ThemeColor::Text : ThemeColor::TextDim; label.get<Themed>().text != color) {
    label.ensure<Themed>().text = color;
    label.modified<Themed>();
  }
}

void DetailPanel::apply(const std::vector<TemplateChange>& changes) {
  std::string text;
  for (const TemplateChange& left : editor_.apply(changes)) {
    text += "\n" + changeText(left, valueOf(left).text) + ": " + applyProblem(left);
  }
  notify(text.empty() ? text : "Not applied:" + text, ThemeColor::Danger);
}

void DetailPanel::applyAll() {
  std::vector<TemplateChange> changes;
  for (const Mark& mark : marks_) {
    if (isOverridden(target_, mark.component, mark.field)) {
      changes.push_back({.entity = target_, .component = mark.component, .field = mark.field});
    }
  }
  apply(changes);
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

flecs::entity DetailPanel::applyButton(flecs::entity component, std::string_view field) const {
  const auto at = std::ranges::find_if(marks_, [&](const Mark& m) { return m.component == component && m.field == field; });
  return at != marks_.end() ? at->apply : flecs::entity{};
}

flecs::entity DetailPanel::crumb(flecs::entity ancestor) const {
  for (const auto& [id, button] : crumbButtons_) {
    if (id == ancestor.id()) {
      return button;
    }
  }
  return {};
}

flecs::entity DetailPanel::commonParent() const {
  std::vector<flecs::entity> above;
  for (flecs::entity e = target_.parent(); e.id() != 0; e = e.parent()) {
    above.push_back(e);  // the nearest first
  }
  std::size_t nearest = 0;
  for (const flecs::entity other : others_) {
    flecs::entity e = other.parent();
    auto at = std::ranges::find(above, e);
    while (e.id() != 0 && at == above.end()) {
      e = e.parent();
      at = std::ranges::find(above, e);
    }
    nearest = std::max(nearest, static_cast<std::size_t>(at - above.begin()));
  }
  return nearest < above.size() ? above[nearest] : flecs::entity{};
}

// The shown entity's ancestors from the top as buttons that select them, then the entity:
// rebuilt when the chain changes.
void DetailPanel::buildCrumbs() {
  std::vector<flecs::entity_t> chain;
  if (several()) {
    chain.push_back(target_.id());  // the title says what: below, only those above it are shown
  }
  for (flecs::entity e = several() ? commonParent() : target_; e.id() != 0 && e.is_alive(); e = e.parent()) {
    chain.push_back(e.id());
    if (e.has<Template>()) {
      break;  // above it is only the scope that holds the templates
    }
  }
  std::ranges::reverse(chain);
  std::vector<std::string> names;
  for (const flecs::entity_t id : chain) {
    names.push_back(crumbLabel(target_.world().entity(id)));
  }
  if (chain == crumbChain_ && names == crumbNames_) {
    return;
  }
  crumbChain_ = chain;
  crumbNames_ = std::move(names);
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
  for (std::size_t i = 0; i + 1 < chain.size(); ++i) {  // not the entity itself: the title says it
    const flecs::entity e = app.entity(chain[i]);
    if (i > 0) {
      makeLabel(crumbs_, "\xE2\x80\xBA", size_, ThemeColor::TextDim);  // U+203A
    }
    const flecs::entity button =
        compose(makeButton(crumbs_, crumbLabel(e), {.role = ThemeColor::Surface, .textSize = size_, .padding = {4, 1, 4, 1}}),
                Tooltip{.text = entityLabel(e)});
    button.observe<Click>([this, e](Click&) {
      actions_.select(e);
    });
    crumbButtons_.emplace_back(e.id(), button);
  }
  // Its end shows: the nearest ancestors. Layout takes it back to the furthest there is.
  crumbs_.ensure<ScrollState>().offset.x = std::numeric_limits<float>::max();
  crumbs_.modified<ScrollState>();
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
  lookedAfter_ = -1;  // the new rows' marks
  fields_.reset(target_, others_);
  parts_.reset({}, {});
  sections_.clear();
  marks_.clear();
  overridable_.clear();
  computedHeader_ = {};
  add_ = {};
  addable_.clear();
  built_ = true;
  content_ = spawn(scroll_, LayoutContainer{.direction = LayoutDirection::Column, .gap = 6, .align = LayoutAlign::Stretch});
  if (!target_.is_valid()) {
    setText(title_, actions_.pin.pinned ? "Deleted: " + lastTitle_ : "Nothing selected");
    makeLabel(content_, actions_.pin.pinned ? "This entity is gone. When Undo brings it back, it shows here again." : "Select an entity in the tree to see its components.", size_, ThemeColor::TextDim)
        .ensure<TextVisual>()
        .wrap = true;
    return;
  }
  const flecs::world app = target_.world();
  // Its components (pairs such as ChildOf and the name are the tree's business): what the
  // application sets first, then components nobody described, then a section with the tags
  // and one with what the engine computes; by name within each. Internal ones are only counted.
  std::vector<flecs::entity> components;
  std::vector<flecs::entity> tags;
  std::vector<flecs::entity> computed;
  int internal = 0;
  target_.each([&](flecs::id id) {
    if (id.is_pair() || id.is_wildcard() || !allHave(id)) {
      return;
    }
    const flecs::entity component = id.entity();
    if (componentRole(component) == ComponentRole::Internal || detail::isFlecsOwn(component)) {
      ++internal;
    } else if (!hasData(component)) {
      tags.push_back(component);
    } else if (componentRole(component) == ComponentRole::Computed) {
      computed.push_back(component);
    } else {
      components.push_back(component);
    }
  });
  const auto order = [](flecs::entity c) { return std::pair{!componentRole(c).has_value(), nameOf(c)}; };
  std::ranges::sort(components, {}, order);
  std::ranges::sort(tags, {}, nameOf);
  std::ranges::sort(computed, {}, nameOf);
  for (const flecs::entity component : components) {
    addSection(content_, component);
  }
  if (!tags.empty()) {
    addTags(tags);
  }
  if (!computed.empty()) {
    const Foldable all = addFoldable(content_, kComputedKey, "Computed");
    const flecs::entity body = all.body;
    computedHeader_ = all.header;
    for (const flecs::entity component : computed) {
      addSection(body, component);
    }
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
    if (reflection.role != ComponentRole::Editable || allHave(component) ||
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
               Dropdown{.options = std::move(names), .groups = std::move(groups), .placeholder = "Add component", .textSize = size_, .maxVisible = 12},
               LayoutItem{SizeRule::fixed(190), SizeRule::fit()});
  add_.observe<SelectionChanged>([this](SelectionChanged& changed) {
    if (changed.index >= 0 && static_cast<std::size_t>(changed.index) < addable_.size()) {
      (void)editor_.addComponent(shownAll().all(), target_.world().entity(addable_[static_cast<std::size_t>(changed.index)]));
    }
  });
}

Foldable DetailPanel::addFoldable(flecs::entity parent, flecs::entity_t key, const std::string& title) {
  // The sections that are no component's stand out from the components' by a tint.
  const ThemeColor color = key == kTagsKey || key == kComputedKey ? ThemeColor::Selection : ThemeColor::Raised;
  return makeFoldable(parent, title, size_, color, folded_, key);
}

bool DetailPanel::isAddedHere(flecs::entity component) const {
  return !several() && componentRole(component) == ComponentRole::Editable && templateOf(target_).is_valid() &&
         !target_.world().entity(target_.get<InstanceOf>().node).has(component) &&
         !detail::isAsGivenByWidget(target_, component);
}

flecs::entity DetailPanel::addRemoveButton(flecs::entity parent, flecs::entity component) {
  const flecs::entity remove =
      compose(makeButton(parent, "×", {.role = ThemeColor::Raised, .textSize = size_, .padding = {6, 0, 6, 0}}),
              Tooltip{.text = "Remove " + nameOf(component) + (several() ? " from all" : "")});
  remove.observe<Click>([this, component](Click& click) {
    click.handled = true;
    (void)editor_.removeComponent(shownAll().all(), component);
  });
  return remove;
}

void DetailPanel::addTags(const std::vector<flecs::entity>& tags) {
  const flecs::entity chips =
      spawn(addFoldable(content_, kTagsKey, "Tags").body,
            LayoutContainer{.direction = LayoutDirection::Row, .gap = 4, .align = LayoutAlign::Center, .wrap = true});
  for (const flecs::entity tag : tags) {
    addTag(chips, tag);
  }
}

// A tag has no fields: its name, and a remove button when the application sets it (the
// engine's own, such as Hovered, are dimmed).
void DetailPanel::addTag(flecs::entity parent, flecs::entity tag) {
  const bool computed = componentRole(tag) == ComponentRole::Computed;
  const flecs::entity chip = spawn(
      parent,
      LayoutContainer{.direction = LayoutDirection::Row, .padding = {6, 2, 6, 2}, .gap = 4, .align = LayoutAlign::Center},
      surface(computed ? ThemeColor::Field : ThemeColor::Raised, ThemeRadius::Control));  // dimmed text is hard to read on the lighter one
  makeLabel(chip, nameOf(tag), size_, computed ? ThemeColor::TextDim : ThemeColor::Text);
  if (isAddedHere(tag)) {
    makeLabel(chip, "added here", size_, ThemeColor::Focus);  // the template has none
  }
  flecs::entity remove;
  if (componentRole(tag) == ComponentRole::Editable) {
    remove = addRemoveButton(chip, tag);
  }
  sections_.push_back(std::make_unique<Section>(Section{.component = tag, .header = {}, .remove = remove}));
}

void DetailPanel::addSection(flecs::entity parent, flecs::entity component) {
  const std::optional<ComponentRole> role = componentRole(component);
  const Foldable section = addFoldable(parent, component.id(), nameOf(component));
  const flecs::entity header = section.header;
  const flecs::entity body = section.body;
  if (isAddedHere(component)) {
    makeLabel(header, "added here", size_, ThemeColor::Focus);  // the template has none
  } else if (!role) {
    makeLabel(header, "not described", size_, ThemeColor::Text);
  }
  flecs::entity remove;
  if (role == ComponentRole::Editable) {
    remove = addRemoveButton(header, component);
  }
  sections_.push_back(std::make_unique<Section>(Section{.component = component, .header = header, .remove = remove}));

  const std::vector<FieldInfo> fields = fieldsOf(component);
  if (!role) {
    const flecs::Component* info = component.try_get<flecs::Component>();
    makeLabel(body, std::to_string(info->size) + " bytes", size_, ThemeColor::TextDim);  // has data: no tag
    return;
  }
  for (const FieldInfo& field : fields) {
    const FieldAccess access{.component = component, .field = field.name, .optionalOf = 0, .member = {}, .presence = false};
    if (role == ComponentRole::Editable) {
      const flecs::entity row = fields_.add(body, access, field.name, field.type, component);
      if (several()) {
        continue;  // what counts instead, and a template's value, are one entity's
      }
      overridable_.push_back({.component = component, .field = field.name, .row = row, .note = {}, .swatch = {}, .text = {}, .by = {}});
      if (!templateOf(target_).is_valid()) {
        continue;
      }
      // An instance's own values stand out, with a button that gives them up and one that
      // gives them to the template (in a second line where four numbers leave no room).
      const flecs::entity label = FieldEditors::labelOf(row);
      const flecs::entity revert =
          compose(makeButton(row, "Revert", {.textSize = size_, .padding = {5, 1, 5, 1}}), Hidden{},
                  Tooltip{.text = "This instance has a value of its own; give it the template's again"});
      revert.observe<Click>([this, component, name = field.name](Click&) { (void)editor_.revert(target_, component, name); });
      const flecs::entity give =
          compose(makeButton(row, "Apply", {.textSize = size_, .padding = {5, 1, 5, 1}}), Hidden{}, Tooltip{});
      give.observe<Click>([this, component, name = field.name](Click&) {
        apply({{.entity = target_, .component = component, .field = name}});
      });
      marks_.push_back({.component = component, .field = field.name, .label = label, .revert = revert, .apply = give});
    } else if (component == component.world().component<WorldTransform2D>() && field.name == "matrix") {
      fields_.addTransformParts(body, access);
    } else {
      fields_.addReadOnly(body, access, field.name, field.type, component);
    }
  }
  if (component == component.world().component<Behaviors>() && !several()) {
    parts_.reset(target_, body);
  }
  if (fields.empty()) {
    body.add<Hidden>();  // only fields tools cannot show: nothing below its header
  }
}

// --- What an instance or a variant does differently ---

// What is in view below the lists stays where it is when they grow or shrink above it. Not when
// the user folds one: its header stays then.
void DetailPanel::holdScroll() {
  const auto heightOf = [](flecs::entity e) {
    const LayoutRect* rect = e.has<Hidden>() ? nullptr : e.try_get<LayoutRect>();
    return rect != nullptr ? rect->size.y : 0.0F;
  };
  const float height = heightOf(changes_) + heightOf(uses_->root());
  const float grown = height - listsHeight_;
  listsHeight_ = height;
  if (grown == 0.0F) {
    return;
  }
  const bool other = heldFor_ != target_;
  const bool byUser = heldFolds_ != uses_->folds();
  heldFor_ = target_;
  heldFolds_ = uses_->folds();
  if (other || byUser) {
    return;
  }
  if (const ScrollState& view = scroll_.get<ScrollState>(); view.offset.y > 0.0F) {
    ScrollState& moved = scroll_.ensure<ScrollState>();
    moved.offset.y = std::max(0.0F, moved.offset.y + grown);
    moved.target.y = std::max(0.0F, moved.target.y + grown);
    scroll_.modified<ScrollState>();
  }
}

void DetailPanel::refreshChanges() {
  std::vector<TemplateChange> found;
  const flecs::entity from = target_.is_valid() && !several() ? templateOf(target_) : flecs::entity{};
  const bool whole = from.is_valid() && instanceRoot(target_) == target_;
  if (from.is_valid()) {
    found = changesOf(target_);
  }
  if (!whole) {
    // An entity in an instance: what is gone from it, or that it was moved, which no other row
    // shows.
    std::erase_if(found, [this](const TemplateChange& change) {
      return change.entity != target_ || (change.kind != TemplateChange::Kind::ComponentRemoved &&
                                          change.kind != TemplateChange::Kind::EntityRemoved &&
                                          change.kind != TemplateChange::Kind::EntityMoved);
    });
  }
  std::vector<ChangeRow> rows;
  std::ranges::transform(found, std::back_inserter(rows), [this](TemplateChange& change) {
    const PresentedValue value = valueOf(change);
    std::string text = changeText(change, value.text);
    std::string problem = applyProblem(change);
    return ChangeRow{.change = std::move(change), .text = std::move(text), .color = value.color, .problem = std::move(problem), .button = {}, .apply = {}};
  });
  const bool missing = std::ranges::any_of(rows, [](const ChangeRow& row) { return row.change.kind != TemplateChange::Kind::EntityMoved; });
  const std::string title =
      (whole ? "Changes to " : missing ? "Not here, unlike in "
                                       : "Unlike in ") +
      (from.is_valid() ? std::string{from.name().c_str()} : "") +
      " (" + std::to_string(rows.size()) + ")";
  const auto same = [](const ChangeRow& a, const ChangeRow& b) {
    return a.text == b.text && a.problem == b.problem && a.change.kind == b.change.kind && a.change.entity == b.change.entity &&
           a.change.component == b.change.component && a.change.node == b.change.node;
  };
  if (title == changesTitle_ && std::ranges::equal(rows, changeRows_, same)) {
    return;
  }
  changesTitle_ = title;
  changeRows_ = std::move(rows);
  buildChanges(whole);
}

std::string DetailPanel::changeText(const TemplateChange& change, const std::string& shown) const {
  using Kind = TemplateChange::Kind;
  const auto entityName = [](flecs::entity e) {
    const Part* part = e.try_get<Part>();
    return part != nullptr && !part->name.empty() ? part->name : entityShortLabel(e);
  };
  const std::string where = change.entity == target_ ? "" : entityName(change.entity) + ": ";
  switch (change.kind) {
    case Kind::Field: {
      std::string value = shown;
      constexpr std::size_t kLongest = 40;
      if (value.size() > kLongest) {
        std::size_t end = kLongest;
        while (end > 0 && (static_cast<unsigned char>(value[end]) & 0xC0U) == 0x80U) {
          --end;  // not inside a character
        }
        value = value.substr(0, end) + "\xE2\x80\xA6";  // U+2026
      }
      return where + nameOf(change.component) + "." + change.field + " = " + value;
    }
    case Kind::ComponentAdded: return "+ " + where + nameOf(change.component);
    case Kind::ComponentRemoved: return "\xE2\x88\x92 " + where + nameOf(change.component);  // U+2212
    case Kind::EntityAdded: return "+ " + entityName(change.entity);
    case Kind::EntityRemoved: return "\xE2\x88\x92 " + where + entityName(change.node);
    case Kind::EntityMoved: {
      // "title: moved into box, before label"; "title: moved to the end".
      const flecs::entity parent = change.entity.parent();
      const flecs::entity before = detail::nodeOf(change.entity).parent();  // the template's
      const bool elsewhere = detail::nodeOf(parent) != before;
      const std::vector<flecs::entity> siblings = detail::childrenOf(parent);
      const auto next = std::next(std::ranges::find(siblings, change.entity));
      std::string text = entityName(change.entity) + ": moved";
      if (elsewhere) {
        text += parent == instanceRoot(change.entity) ? " out of " + entityName(before) : " into " + entityName(parent);
      }
      if (next != siblings.end()) {
        return text + (elsewhere ? ", before " : " before ") + entityName(*next);
      }
      return text + (elsewhere ? "" : " to the end");
    }
  }
  return {};
}

void DetailPanel::buildChanges(bool whole) {
  using Kind = TemplateChange::Kind;
  std::vector<flecs::entity> old;
  changes_.children([&old](flecs::entity c) { old.push_back(c); });
  for (const flecs::entity c : old) {
    c.destruct();
  }
  // For a whole instance also when there are none: the first change then moves what is
  // below, perhaps the field being edited, by a row only.
  setShown(changes_, whole || !changeRows_.empty());
  if (!whole && changeRows_.empty()) {
    return;
  }
  const ButtonStyle small{.textSize = size_, .padding = {5, 1, 5, 1}};
  const Foldable section = addFoldable(changes_, kChangesKey, changesTitle_);
  if (whole && !changeRows_.empty()) {
    // The panel does not scroll sideways: a row that cannot narrow would push it out of its pane.
    section.header.ensure<LayoutContainer>().wrap = true;
    const ButtonStyle onHeader{.role = ThemeColor::Surface, .textSize = size_, .padding = small.padding};  // not the header's color
    const flecs::entity all = compose(makeButton(section.header, "Revert all", onHeader),
                                      Tooltip{.text = "Makes it what its template is, in one undo step"});
    all.observe<Click>([this](Click& click) {
      click.handled = true;
      std::vector<TemplateChange> changes;
      std::ranges::transform(changeRows_, std::back_inserter(changes), &ChangeRow::change);
      (void)editor_.revert(changes);
    });
    const flecs::entity give = compose(
        makeButton(section.header, "Apply all", onHeader),
        Tooltip{.text = "Makes the template what this is, in one undo step: its other instances follow. What is this "
                        "one's own (its place, its part name) stays out."});
    give.observe<Click>([this](Click& click) {
      click.handled = true;
      std::vector<TemplateChange> changes;
      std::ranges::transform(changeRows_, std::back_inserter(changes), &ChangeRow::change);
      apply(changes);
    });
  }
  constexpr std::size_t kMost = 60;
  for (std::size_t i = 0; i < std::min(changeRows_.size(), kMost); ++i) {
    ChangeRow& row = changeRows_[i];
    const flecs::entity line = spawn(
        section.body,
        LayoutContainer{.direction = LayoutDirection::Row, .padding = {6, 1, 0, 1}, .gap = 6, .align = LayoutAlign::Center},
        BoxVisual{}, Themed{.box = ThemeColor::Surface, .interactive = true, .radius = ThemeRadius::Control}, Interactive{});
    makeLabel(line, row.text, size_, ThemeColor::Text).set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
        .ensure<TextVisual>().wrap = true;
    if (row.color) {
      setSwatchColor(makeSwatch(line), *row.color);
    }
    line.observe<Click>([this, entity = row.change.entity](Click& click) {
      if (!click.handled && entity.is_alive()) {
        click.handled = true;
        actions_.select(entity);
      }
    });
    const Kind kind = row.change.kind;
    const bool added = kind == Kind::ComponentAdded || kind == Kind::EntityAdded;
    const bool given = kind == Kind::ComponentAdded && detail::valueGivenByWidget(row.change.entity, row.change.component);
    const bool moved = kind == Kind::EntityMoved;
    row.button = compose(makeButton(line, kind == Kind::Field || given ? "Revert" : moved ? "Put back"
                                                                                : added   ? "Remove"
                                                                                          : "Restore",
                                    small),
                         Tooltip{.text = kind == Kind::Field ? "Gives it the template's value again"
                                         : moved             ? "Puts it where the template has it"
                                         : given             ? "Makes it what the widget gives it again"
                                         : added             ? "Takes it away: the template has none"
                                                             : "Brings it back as the template has it"});
    row.button.observe<Click>([this, change = row.change](Click& click) {
      click.handled = true;
      (void)editor_.revert({change});
    });
    row.apply = compose(makeButton(line, "Apply", small), Tooltip{});
    showApplicable(row.apply, row.change, row.problem);
    row.apply.observe<Click>([this, change = row.change](Click& click) {
      click.handled = true;
      apply({change});
    });
  }
  if (changeRows_.size() > kMost) {
    makeLabel(section.body, "... and " + std::to_string(changeRows_.size() - kMost) + " more", size_, ThemeColor::TextDim);
  }
}

}  // namespace plum::dev
