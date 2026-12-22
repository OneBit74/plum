// The Inspector's detail panel (detail_panel.hpp): an editor per described field of the
// selected entity's components, chosen by the field's flecs meta type.
#include "detail_panel.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <span>
#include <utility>

#include <glm/glm.hpp>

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
#include "plum/render/affine2d.hpp"
#include "entity_tree.hpp"

namespace plum::dev {

struct DetailPanel::Row {
  FieldAccess access;
  std::string path;  // as FieldEditor names it (the undo step's label)
  flecs::entity editor;
  // Shows the application's value (JSON) in the editor; false when it cannot now (its text
  // is being typed): it is offered again next frame.
  std::function<bool(const std::string&)> show;
  std::optional<std::string> shown;
};

struct DetailPanel::Section {
  flecs::entity component;  // the application's
  flecs::entity header;
  flecs::entity remove;
};

namespace {

constexpr std::string_view kFolded = "\xE2\x80\xBA";    // U+203A, as the tree view's arrows
constexpr std::string_view kUnfolded = "\xE2\x8C\x84";  // U+2304
constexpr float kLabelWidth = 112.0F;
constexpr float kIndent = 12.0F;

// --- JSON values through flecs meta (in the application's world) ---

std::string ownedJson(char* json) {
  if (json == nullptr) {
    return {};
  }
  std::string text{json};
  ecs_os_free(json);
  return text;
}

std::optional<std::string> toJson(const flecs::world& world, flecs::entity_t type, const void* value) {
  char* json = ecs_ptr_to_json(world, type, value);
  if (json == nullptr) {
    return std::nullopt;
  }
  return ownedJson(json);
}

// A default-constructed value of a described type, for parsing into.
class Scratch {
 public:
  Scratch(const flecs::world& world, flecs::entity_t type) : world_(world), value_(ecs_value_new(world, type)) {}
  Scratch(const Scratch&) = delete;
  Scratch& operator=(const Scratch&) = delete;
  Scratch(Scratch&&) = delete;
  Scratch& operator=(Scratch&&) = delete;
  ~Scratch() {
    if (value_.ptr != nullptr) {
      ecs_value_fini(world_, &value_);
    }
  }
  [[nodiscard]] bool parse(std::string_view json) {
    if (value_.ptr == nullptr) {
      return false;
    }
    const std::string text{json};
    const char* end = ecs_ptr_from_json(world_, value_.type, value_.ptr, text.c_str(), nullptr);
    return end != nullptr && *end == '\0';
  }
  [[nodiscard]] void* get() const { return value_.ptr; }
  [[nodiscard]] const ecs_value_t& value() const { return value_; }
  [[nodiscard]] flecs::entity_t type() const { return value_.type; }

 private:
  flecs::world world_;
  ecs_value_t value_;
};

struct Located {
  void* pointer;
  flecs::entity_t type;
};

std::optional<Located> locate(const flecs::world& world, flecs::entity_t type, void* value, std::string_view member) {
  ecs_meta_cursor_t cursor = ecs_meta_cursor(world, type, value);
  if (ecs_meta_push(&cursor) != 0) {
    return std::nullopt;
  }
  const std::string dotted{member};
  if (ecs_meta_try_dotmember(&cursor, dotted.c_str()) != 0) {
    return std::nullopt;
  }
  return Located{.pointer = ecs_meta_get_ptr(&cursor), .type = ecs_meta_get_type(&cursor)};
}

std::string defaultJson(const flecs::world& world, flecs::entity_t type) {
  const Scratch value{world, type};
  return value.get() != nullptr ? toJson(world, type, value.get()).value_or("") : std::string{};
}

// `member` of a `type` value given as JSON.
std::optional<std::string> memberJson(const flecs::world& world, flecs::entity_t type, std::string_view json,
                                      std::string_view member) {
  Scratch value{world, type};
  if (!value.parse(json)) {
    return std::nullopt;
  }
  const std::optional<Located> at = locate(world, type, value.get(), member);
  return at ? toJson(world, at->type, at->pointer) : std::nullopt;
}

// A `type` value given as JSON with `member` set to `memberValue`.
std::optional<std::string> withMember(const flecs::world& world, flecs::entity_t type, std::string_view json,
                                      std::string_view member, std::string_view memberValue) {
  Scratch value{world, type};
  if (!value.parse(json)) {
    return std::nullopt;
  }
  const std::optional<Located> at = locate(world, type, value.get(), member);
  if (!at) {
    return std::nullopt;
  }
  Scratch part{world, at->type};
  if (!part.parse(memberValue)) {
    return std::nullopt;
  }
  ecs_value_t target{.type = at->type, .ptr = at->pointer};
  ecs_value_copy(world, &target, &part.value());
  return toJson(world, type, value.get());
}

std::string_view trimmed(std::string_view text) {
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
    text.remove_prefix(1);
  }
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
    text.remove_suffix(1);
  }
  return text;
}

// An optional's value from its JSON ([] or [value]); empty when it has none.
std::string optionalValue(std::string_view json) {
  json = trimmed(json);
  if (json.size() < 2 || json.front() != '[' || json.back() != ']') {
    return {};
  }
  return std::string{trimmed(json.substr(1, json.size() - 2))};
}

std::string jsonString(const flecs::world& world, const std::string& text) {
  const char* chars = text.c_str();
  return toJson(world, flecs::String, static_cast<const void*>(&chars)).value_or("\"\"");
}

std::optional<std::string> stringFromJson(const flecs::world& world, std::string_view json) {
  char* chars = nullptr;
  const std::string text{json};
  const char* end = ecs_ptr_from_json(world, flecs::String, static_cast<void*>(&chars), text.c_str(), nullptr);
  std::optional<std::string> result;
  if (end != nullptr && *end == '\0') {
    result = chars != nullptr ? std::string{chars} : std::string{};
  }
  if (chars != nullptr) {
    ecs_os_free(chars);
  }
  return result;
}

// A JSON number ("Inf" and "NaN" come quoted).
std::optional<double> numberFromJson(std::string_view json) {
  json = trimmed(json);
  if (json.size() >= 2 && json.front() == '"' && json.back() == '"') {
    json = json.substr(1, json.size() - 2);
  }
  const std::string text{json};
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  if (text.empty() || end == nullptr || *end != '\0') {
    return std::nullopt;
  }
  return value;
}

std::string numberJson(float value, bool real) {
  if (!real) {
    return std::to_string(std::llround(value));
  }
  char text[32];
  const std::to_chars_result result = std::to_chars(text, text + sizeof text, value);
  return {text, result.ptr};
}

// A number as people write it: at most two decimals, no trailing zeros.
std::string compactNumber(double value) {
  if (std::isnan(value)) {
    return "NaN";
  }
  if (std::isinf(value)) {
    return value > 0 ? "\xE2\x88\x9E" : "-\xE2\x88\x9E";  // U+221E
  }
  char text[48];
  std::snprintf(text, sizeof text, "%.2f", value);
  std::string result = text;
  while (result.back() == '0') {
    result.pop_back();
  }
  if (result.back() == '.') {
    result.pop_back();
  }
  return result == "-0" ? "0" : result;
}

std::string joined(std::string_view path, std::string_view member) {
  if (path.empty() || member.empty()) {
    return std::string{path.empty() ? member : path};
  }
  return std::string{path} + "." + std::string{member};
}

// --- Which editor a type gets ---

enum class Editor : std::uint8_t { Bool, Number, Enum, Text, Color, Inline, Struct, Entity, Json };

bool numeric(ecs_primitive_kind_t kind) {
  switch (kind) {
    case EcsU8:
    case EcsU16:
    case EcsU32:
    case EcsI8:
    case EcsI16:
    case EcsI32:
    case EcsF32:
    case EcsF64:
    case EcsByte:
      return true;
    default:
      return false;  // 64-bit integers (keys, ids) do not fit a float: edited as JSON
  }
}

bool unsignedKind(ecs_primitive_kind_t kind) {
  return kind == EcsU8 || kind == EcsU16 || kind == EcsU32 || kind == EcsByte;
}

bool realKind(ecs_primitive_kind_t kind) { return kind == EcsF32 || kind == EcsF64; }

bool numericType(flecs::entity type) {
  const EcsPrimitive* primitive = type.try_get<EcsPrimitive>();
  return primitive != nullptr && numeric(primitive->kind);
}

std::string lower(std::string_view text) {
  std::string result{text};
  std::ranges::transform(result, result.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
  return result;
}

// A vec4 that holds a color: marked as one on the type it belongs to (markColors; the
// engine marks its own), else by its name (color, tint) for undescribed habits.
bool colorField(flecs::entity type, std::string_view name, flecs::entity owner) {
  if (type != type.world().component<glm::vec4>()) {
    return false;
  }
  if (isColorMember(owner, name)) {
    return true;
  }
  const std::string n = lower(name);
  return n.find("color") != std::string::npos || n.find("tint") != std::string::npos;
}

Editor editorFor(flecs::entity type, std::string_view name, flecs::entity owner) {
  if (const EcsPrimitive* primitive = type.try_get<EcsPrimitive>()) {
    if (primitive->kind == EcsBool) {
      return Editor::Bool;
    }
    if (primitive->kind == EcsEntity) {
      return Editor::Entity;  // edited as its path in JSON; shown by its line
    }
    return numeric(primitive->kind) ? Editor::Number : Editor::Json;
  }
  if (type.has<EcsEnum>()) {
    return Editor::Enum;
  }
  if (const EcsOpaque* opaque = type.try_get<EcsOpaque>()) {
    if (opaque->as_type == flecs::Entity) {
      return Editor::Entity;  // flecs::entity members
    }
    return opaque->as_type == flecs::String ? Editor::Text : Editor::Json;
  }
  if (type.has<EcsStruct>()) {
    if (colorField(type, name, owner)) {
      return Editor::Color;
    }
    const std::vector<FieldInfo> members = fieldsOf(type);
    const bool small = !members.empty() && members.size() <= 4 &&
                       std::ranges::all_of(members, [](const FieldInfo& m) { return numericType(m.type); });
    return small ? Editor::Inline : Editor::Struct;
  }
  return Editor::Json;
}

// A value as a line of text for a read-only row: numbers without JSON's noise, vectors as
// their numbers ("350, 23"), enums and strings without quotes, colors as hex.
std::string presentValue(const flecs::world& app, flecs::entity type, Editor kind, std::string_view json) {
  switch (kind) {
    case Editor::Number: {
      const std::optional<double> value = numberFromJson(json);
      return value ? compactNumber(*value) : std::string{json};
    }
    case Editor::Bool:
      return trimmed(json) == "true" ? "yes" : "no";
    case Editor::Enum: {
      std::string_view name = trimmed(json);
      if (name.size() >= 2 && name.front() == '"') {
        name = name.substr(1, name.size() - 2);
      }
      return std::string{name};
    }
    case Editor::Text:
      return stringFromJson(app, json).value_or(std::string{json});
    case Editor::Color: {
      glm::vec4 color{0.0F};
      const std::string text{json};
      return ecs_ptr_from_json(app, app.component<glm::vec4>(), &color, text.c_str(), nullptr) != nullptr
                 ? colorToHex(color, color.a < 1.0F)
                 : text;
    }
    case Editor::Inline: {
      std::string line;
      for (const FieldInfo& member : fieldsOf(type)) {
        const std::optional<std::string> part = memberJson(app, type, json, member.name);
        const std::optional<double> value = part ? numberFromJson(*part) : std::nullopt;
        line += (line.empty() ? "" : ", ") + (value ? compactNumber(*value) : std::string{"?"});
      }
      return line;
    }
    case Editor::Entity: {
      // A path, "#<id>" for unnamed ones; "#0": none.
      std::string_view path = trimmed(json);
      if (path.size() >= 2 && path.front() == '"') {
        path = path.substr(1, path.size() - 2);
      }
      if (path.empty() || path == "#0" || path == "0") {
        return "none";
      }
      const flecs::entity entity = app.lookup(std::string{path}.c_str());
      return entity.is_valid() && entity.is_alive() ? entityLabel(entity) : std::string{path} + " (gone)";
    }
    case Editor::Struct:
    case Editor::Json:
      break;
  }
  return std::string{json};
}

// --- Undo steps ---

// An undo step of the Inspector: counts the application changes its undo and redo make.
class Counted final : public UndoCommand {
 public:
  Counted(std::unique_ptr<UndoCommand> inner, int& writes) : inner_(std::move(inner)), writes_(writes) {}
  void undo() override {
    inner_->undo();
    ++writes_;
  }
  void redo() override {
    inner_->redo();
    ++writes_;
  }
  bool absorb(UndoCommand& next) override {
    auto* counted = dynamic_cast<Counted*>(&next);
    return counted != nullptr && inner_->absorb(*counted->inner_);
  }

 private:
  std::unique_ptr<UndoCommand> inner_;
  int& writes_;
};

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

void setText(flecs::entity label, const std::string& text) {
  if (label.get<TextVisual>().text != text) {
    label.ensure<TextVisual>().text = text;
    label.modified<TextVisual>();
  }
}

}  // namespace

// --- FieldAccess ---

std::optional<std::string> FieldAccess::read(flecs::entity entity) const {
  std::optional<std::string> raw = readField(entity, component, field);
  if (!raw || optionalOf == 0) {
    return raw;
  }
  std::string value = optionalValue(*raw);
  if (presence) {
    return value.empty() ? "false" : "true";
  }
  const flecs::world world = entity.world();
  if (value.empty()) {
    value = defaultJson(world, optionalOf);
  }
  return member.empty() ? std::optional{value} : memberJson(world, optionalOf, value, member);
}

bool FieldAccess::write(flecs::entity entity, std::string_view json) const {
  if (optionalOf == 0) {
    return writeField(entity, component, field, json);
  }
  if (presence && json == "false") {
    return writeField(entity, component, field, "[]");
  }
  const FieldAccess whole{.component = component, .field = field, .optionalOf = optionalOf, .member = {}, .presence = false};
  const std::optional<std::string> value = whole.read(entity);  // the default while unset
  if (!value) {
    return false;
  }
  std::optional<std::string> next{*value};
  if (!presence) {
    next = member.empty() ? std::optional{std::string{json}} : withMember(entity.world(), optionalOf, *value, member, json);
  }
  return next && writeField(entity, component, field, "[" + *next + "]");
}

// --- DetailPanel ---

DetailPanel::DetailPanel(flecs::entity parent, UndoStack& history, StructureEditor& editor, int& writes, float textSize,
                         std::function<void(flecs::entity)> select)
    : history_(history), editor_(editor), writes_(writes), size_(textSize), select_(std::move(select)) {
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
  for (const std::unique_ptr<Row>& row : rows_) {
    std::optional<std::string> value = row->access.read(target_);
    if (value && value != row->shown && row->show(*value)) {
      row->shown = std::move(value);
    }
  }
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

flecs::entity DetailPanel::editor(flecs::entity component, std::string_view path) const {
  for (const std::unique_ptr<Row>& row : rows_) {
    if (row->access.component == component && row->path == path) {
      return row->editor;
    }
  }
  return {};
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
  rows_.clear();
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
      topRow_ = {};
      addField(body, access, field.name, field.type, component, 0);
      if (!topRow_.is_valid() || !templateOf(target_).is_valid()) {
        continue;
      }
      // An instance's own values stand out, with a button that gives them up.
      flecs::entity label;
      topRow_.children([&](flecs::entity child) { label = label.is_valid() ? label : child; });
      const flecs::entity revert =
          compose(makeButton(topRow_, "Revert", {.textSize = size_, .padding = {5, 1, 5, 1}}), Hidden{},
                  Tooltip{.text = "This instance has a value of its own; give it the template's again"});
      revert.observe<Click>([this, component, name = field.name](Click&) { (void)editor_.revert(target_, component, name); });
      marks_.push_back({.component = component, .field = field.name, .label = label, .revert = revert});
    } else if (component == component.world().component<WorldTransform2D>() && field.name == "matrix") {
      addTransformParts(body, access);
    } else {
      addReadOnly(body, access, field.name, field.type, component, 0);
    }
  }
  if (fields.empty()) {
    body.add<Hidden>();  // a tag: nothing to show below its header
  }
}

flecs::entity DetailPanel::fieldRow(flecs::entity parent, const std::string& name, int depth) {
  const float indent = kIndent * static_cast<float>(depth);
  const flecs::entity row = spawn(
      parent, LayoutContainer{.direction = LayoutDirection::Row, .padding = {indent, 0, 0, 0}, .gap = 6, .align = LayoutAlign::Center});
  const flecs::entity label = makeLabel(row, name, size_, ThemeColor::TextDim);
  label.set<LayoutItem>({SizeRule::fixed(kLabelWidth - indent), SizeRule::fit()});
  label.ensure<TextVisual>().wrap = true;
  if (depth == 0) {
    topRow_ = row;
  }
  return row;
}

void DetailPanel::addField(flecs::entity parent, const FieldAccess& access, const std::string& name, flecs::entity type,
                           flecs::entity owner, int depth) {
  const flecs::world world = type.world();
  if (const OptionalType* optional = type.try_get<OptionalType>()) {
    // A checkbox for whether it has a value, then the value's editor (the type's default
    // while unset; editing it sets it).
    const flecs::entity row = fieldRow(parent, name, depth);
    FieldAccess presence = access;
    presence.optionalOf = optional->value;
    presence.presence = true;
    checkbox(row, presence, access.field + "?");
    const flecs::entity value = world.entity(optional->value);
    FieldAccess inner = access;
    inner.optionalOf = optional->value;
    const Editor kind = editorFor(value, name, owner);
    if (kind == Editor::Struct || kind == Editor::Json) {
      json(row, access);  // the whole optional as JSON ([] or [value])
    } else {
      addEditor(row, parent, inner, value, name, owner);
    }
    return;
  }
  if (editorFor(type, name, owner) == Editor::Struct && access.optionalOf == 0) {
    (void)fieldRow(parent, name, depth);  // a caption, its members below
    for (const FieldInfo& member : fieldsOf(type)) {
      FieldAccess part = access;
      part.field = joined(access.field, member.name);
      addField(parent, part, member.name, member.type, type, depth + 1);
    }
    return;
  }
  addEditor(fieldRow(parent, name, depth), parent, access, type, name, owner);
}

void DetailPanel::addEditor(flecs::entity row, flecs::entity below, const FieldAccess& access, flecs::entity type,
                            const std::string& name, flecs::entity owner) {
  switch (editorFor(type, name, owner)) {
    case Editor::Bool: checkbox(row, access, joined(access.field, access.member)); break;
    case Editor::Number: number(row, access, type, 88.0F); break;
    case Editor::Enum: dropdown(row, access, type); break;
    case Editor::Text: text(row, access); break;
    case Editor::Color: color(row, below, access); break;
    case Editor::Inline:
      for (const FieldInfo& member : fieldsOf(type)) {
        FieldAccess part = access;
        if (access.optionalOf != 0) {
          part.member = joined(access.member, member.name);
        } else {
          part.field = joined(access.field, member.name);
        }
        number(row, part, member.type, 52.0F).editor.set<Tooltip>({.text = member.name});
      }
      break;
    case Editor::Struct:
    case Editor::Entity:
    case Editor::Json: json(row, access); break;
  }
}

// What the engine computes, shown as the editors would show it, without editing: numbers
// as numbers, vectors as their numbers, enums by name, colors as a swatch, structs as their
// members; JSON only for what has no simpler form (lists, entities).
void DetailPanel::addReadOnly(flecs::entity parent, const FieldAccess& access, const std::string& name,
                              flecs::entity type, flecs::entity owner, int depth) {
  const flecs::world app = type.world();
  if (const OptionalType* optional = type.try_get<OptionalType>()) {
    const flecs::entity value = app.entity(optional->value);
    const Editor kind = editorFor(value, name, owner);
    addReadOnlyLine(parent, access, access.field, name, depth, [app, value, kind](const std::string& json) {
      const std::string inner = optionalValue(json);
      return inner.empty() ? std::string{"unset"} : presentValue(app, value, kind, inner);
    });
    return;
  }
  const Editor kind = editorFor(type, name, owner);
  if (kind == Editor::Struct) {
    (void)fieldRow(parent, name, depth);  // a caption, its members below
    for (const FieldInfo& member : fieldsOf(type)) {
      FieldAccess part = access;
      part.field = joined(access.field, member.name);
      addReadOnly(parent, part, member.name, member.type, type, depth + 1);
    }
    return;
  }
  if (kind == Editor::Color) {
    const flecs::entity row = fieldRow(parent, name, depth);
    const flecs::entity swatch =
        spawn(row, BoxVisual{}, BorderVisual{.width = 1.0F}, Themed{.border = ThemeColor::Border, .radius = ThemeRadius::Control},
              LayoutItem{SizeRule::fixed(36), SizeRule::fixed(18)}, FieldEditor{access.component.id(), access.field});
    const flecs::entity hex = makeLabel(row, "", size_, ThemeColor::Text);
    hex.ensure<TextVisual>().features = "tnum";
    Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = access.field, .editor = swatch, .show = {}, .shown = {}}));
    r.show = [swatch, hex, app](const std::string& json) {
      glm::vec4 color{0.0F};
      if (ecs_ptr_from_json(app, app.component<glm::vec4>(), &color, json.c_str(), nullptr) != nullptr) {
        swatch.ensure<BoxVisual>().color = color;
        swatch.modified<BoxVisual>();
        setText(hex, colorToHex(color, color.a < 1.0F));
      }
      return true;
    };
    return;
  }
  addReadOnlyLine(parent, access, access.field, name, depth,
                  [app, type, kind](const std::string& json) { return presentValue(app, type, kind, json); });
}

void DetailPanel::addReadOnlyLine(flecs::entity parent, const FieldAccess& access, const std::string& path,
                                  const std::string& name, int depth, std::function<std::string(const std::string&)> present) {
  const flecs::entity row = fieldRow(parent, name, depth);
  const flecs::entity value = spawn(row, TextVisual{.size = size_, .features = "tnum", .wrap = true},
                                    Themed{.text = ThemeColor::Text}, LayoutItem{SizeRule::grow(), SizeRule::fit()},
                                    FieldEditor{access.component.id(), path});
  Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = path, .editor = value, .show = {}, .shown = {}}));
  r.show = [value, present = std::move(present)](const std::string& json) {
    setText(value, present(json));
    return true;
  };
}

void DetailPanel::addTransformParts(flecs::entity parent, const FieldAccess& access) {
  const flecs::world app = access.component.world();
  const auto parts = [app](const std::string& json) {
    glm::mat3 matrix{1.0F};
    (void)ecs_ptr_from_json(app, app.component<glm::mat3>(), &matrix, json.c_str(), nullptr);
    return decomposeAffine2D(matrix);
  };
  addReadOnlyLine(parent, access, "position", "position", 0, [parts](const std::string& json) {
    const glm::vec2 p = parts(json).translation;
    return compactNumber(p.x) + ", " + compactNumber(p.y);
  });
  addReadOnlyLine(parent, access, "rotation", "rotation", 0, [parts](const std::string& json) {
    return compactNumber(glm::degrees(parts(json).rotation)) + "\xC2\xB0";  // degree sign
  });
  addReadOnlyLine(parent, access, "scale", "scale", 0, [parts](const std::string& json) {
    const glm::vec2 s = parts(json).scale;
    return compactNumber(s.x) + ", " + compactNumber(s.y);
  });
}

DetailPanel::Row& DetailPanel::keep(std::unique_ptr<Row> row) {
  rows_.push_back(std::move(row));
  return *rows_.back();
}

DetailPanel::Row& DetailPanel::number(flecs::entity row, const FieldAccess& access, flecs::entity type, float width) {
  const ecs_primitive_kind_t kind = type.get<EcsPrimitive>().kind;
  const bool real = realKind(kind);
  const std::string path = joined(access.field, access.member);
  const flecs::entity editor =
      spawn(row,
            NumberField{.min = unsignedKind(kind) ? 0.0F : -std::numeric_limits<float>::infinity(),
                        .step = real ? 0.0F : 1.0F,
                        .decimals = real ? 2 : 0,
                        .buttons = false,
                        .width = width,
                        .size = size_},
            FieldEditor{access.component.id(), path});
  Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = path, .editor = editor, .show = {}, .shown = {}}));
  editor.observe<ValueChanged>([this, &r, real](ValueChanged& changed) { write(r, numberJson(changed.value, real), true); });
  r.show = [editor](const std::string& json) {
    const std::optional<double> value = numberFromJson(json);
    if (!value) {
      return true;
    }
    const auto shown = static_cast<float>(*value);
    if (editor.get<NumberField>().value != shown) {
      editor.ensure<NumberField>().value = shown;
      editor.modified<NumberField>();
    }
    return true;
  };
  return r;
}

DetailPanel::Row& DetailPanel::checkbox(flecs::entity row, const FieldAccess& access, std::string path) {
  const flecs::entity editor = spawn(row, Checkbox{.size = size_}, FieldEditor{access.component.id(), path});
  Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = std::move(path), .editor = editor, .show = {}, .shown = {}}));
  editor.observe<Toggled>([this, &r](Toggled& toggled) { write(r, toggled.on ? "true" : "false", false); });
  r.show = [editor](const std::string& json) {
    const bool on = trimmed(json) == "true";
    if (editor.get<Checkbox>().checked != on) {
      editor.ensure<Checkbox>().checked = on;
      editor.modified<Checkbox>();
    }
    return true;
  };
  return r;
}

DetailPanel::Row& DetailPanel::dropdown(flecs::entity row, const FieldAccess& access, flecs::entity type) {
  std::vector<std::string> names;
  type.children([&names](flecs::entity constant) {
    if (constant.has(flecs::Constant) || constant.has(flecs::Constant, flecs::Wildcard)) {  // tag, or (Constant, value)
      names.emplace_back(constant.name().c_str());
    }
  });
  const std::string path = joined(access.field, access.member);
  const flecs::entity editor = spawn(row, Dropdown{.options = names, .size = size_, .maxVisible = 10},
                                     LayoutItem{SizeRule::fixed(150), SizeRule::fit()}, FieldEditor{access.component.id(), path});
  Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = path, .editor = editor, .show = {}, .shown = {}}));
  editor.observe<SelectionChanged>([this, &r, names](SelectionChanged& changed) {
    if (changed.index >= 0 && static_cast<std::size_t>(changed.index) < names.size()) {
      write(r, "\"" + names[static_cast<std::size_t>(changed.index)] + "\"", false);
    }
  });
  r.show = [editor, names](const std::string& json) {
    std::string_view name = trimmed(json);
    if (name.size() >= 2 && name.front() == '"') {
      name = name.substr(1, name.size() - 2);
    }
    const auto found = std::ranges::find(names, name);
    const int index = found != names.end() ? static_cast<int>(found - names.begin()) : -1;
    if (editor.get<Dropdown>().selected != index) {
      editor.ensure<Dropdown>().selected = index;
      editor.modified<Dropdown>();
    }
    return true;
  };
  return r;
}

DetailPanel::Row& DetailPanel::text(flecs::entity row, const FieldAccess& access) {
  const std::string path = joined(access.field, access.member);
  const flecs::entity editor = spawn(row, TextField{.size = size_}, LayoutItem{SizeRule::grow(), SizeRule::fit()},
                                     FieldEditor{access.component.id(), path});
  Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = path, .editor = editor, .show = {}, .shown = {}}));
  const flecs::world app = access.component.world();
  editor.observe<TextChanged>([this, &r, editor, app] {
    write(r, jsonString(app, editor.get<TextField>().text()), true);  // as typed: one undo step per burst
  });
  r.show = [editor, app](const std::string& json) {
    if (editor.has<Focused>()) {
      return false;  // being typed: shown once it loses focus
    }
    const std::optional<std::string> value = stringFromJson(app, json);
    if (value && editor.get<TextField>().text() != *value) {
      TextField& field = editor.ensure<TextField>();
      field.editor.setText(*value);
      editor.modified<TextField>();
    }
    return true;
  };
  return r;
}

DetailPanel::Row& DetailPanel::color(flecs::entity row, flecs::entity below, const FieldAccess& access) {
  const std::string path = joined(access.field, access.member);
  const flecs::entity swatch =
      spawn(row, BoxVisual{}, BorderVisual{.width = 1.0F}, Themed{.border = ThemeColor::Border, .radius = ThemeRadius::Control},
            LayoutItem{SizeRule::fixed(36), SizeRule::fixed(18)}, Interactive{}, Tooltip{.text = "Pick a color"});
  const flecs::entity hex = makeLabel(row, "", size_, ThemeColor::Text);
  hex.ensure<TextVisual>().features = "tnum";
  const flecs::entity picker =
      spawn(below, ColorPicker{.size = 150}, FieldEditor{access.component.id(), path});
  picker.add<Hidden>();
  swatch.observe<Click>([picker](Click&) {
    if (picker.has<Hidden>()) {
      picker.remove<Hidden>();
    } else {
      picker.add<Hidden>();
    }
  });
  Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = path, .editor = picker, .show = {}, .shown = {}}));
  const flecs::world app = access.component.world();
  picker.observe<ColorChanged>([this, &r, app](ColorChanged& changed) {
    write(r, toJson(app, app.component<glm::vec4>(), &changed.color).value_or(""), true);
  });
  r.show = [swatch, hex, picker, app](const std::string& json) {
    glm::vec4 value{0.0F};
    if (ecs_ptr_from_json(app, app.component<glm::vec4>(), &value, json.c_str(), nullptr) == nullptr) {
      return true;
    }
    swatch.ensure<BoxVisual>().color = value;
    swatch.modified<BoxVisual>();
    setText(hex, colorToHex(value, value.a < 1.0F));
    if (picker.get<ColorPicker>().color != value) {
      picker.ensure<ColorPicker>().color = value;
      picker.modified<ColorPicker>();
    }
    return true;
  };
  return r;
}

DetailPanel::Row& DetailPanel::json(flecs::entity row, const FieldAccess& access) {
  // The whole field (an optional's value is the optional's here).
  FieldAccess whole = access;
  whole.optionalOf = 0;
  whole.member.clear();
  whole.presence = false;
  const flecs::entity editor = spawn(row, TextField{.size = size_}, LayoutItem{SizeRule::grow(), SizeRule::fit()},
                                     FieldEditor{access.component.id(), whole.field},
                                     Tooltip{.text = "JSON; Enter applies"});
  Row& r = keep(std::make_unique<Row>(Row{.access = whole, .path = whole.field, .editor = editor, .show = {}, .shown = {}}));
  const auto apply = [this, &r, editor] { write(r, editor.get<TextField>().text(), false); };
  editor.observe<TextSubmitted>(apply);
  editor.observe<FocusLost>(apply);
  r.show = [editor](const std::string& json) {
    if (editor.has<Focused>()) {
      return false;
    }
    if (editor.get<TextField>().text() != json) {
      editor.ensure<TextField>().editor.setText(json);
      editor.modified<TextField>();
    }
    return true;
  };
  return r;
}

void DetailPanel::write(Row& row, std::string_view json, bool mergeable) {
  if (!target_.is_alive()) {
    return;
  }
  const FieldAccess& access = row.access;
  std::optional<std::string> before = readField(target_, access.component, access.field);
  const bool written = before && access.write(target_, json);
  row.shown.reset();  // shown again from the application: an entry that did not fit goes back
  if (!written) {
    return;
  }
  ++writes_;
  std::optional<std::string> after = readField(target_, access.component, access.field);
  if (after && *after != *before) {
    history_.push("Change " + nameOf(access.component) + "." + row.path,
                  std::make_unique<Counted>(std::make_unique<FieldChange>(target_, access.component, access.field,
                                                                          std::move(*before), std::move(*after)),
                                            writes_),
                  mergeable);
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
