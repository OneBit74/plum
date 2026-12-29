// SPDX-License-Identifier: MPL-2.0
#include "field_editors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/undo.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "ascii.hpp"
#include "counted_step.hpp"
#include "entity_tree.hpp"
#include "entity_tree_walk.hpp"
#include "mixed_number.hpp"
#include "panel_parts.hpp"
#include "several_change.hpp"
#include "value_json.hpp"

namespace plum::dev {

using namespace detail;  // the ECS module's internal helpers

struct FieldEditors::Row {
  FieldAccess access;
  std::string path;  // as FieldEditor names it (the undo step's label)
  flecs::entity editor;
  // Shows the application's value (JSON) in the editor; false when it cannot now (its text
  // is being typed): it is offered again next frame.
  std::function<bool(const std::string&)> show;
  std::optional<std::string> shown;
  bool mixed{false};  // several entities, whose values differ: show() shows kMixed then
  // What each had when a mixed value was edited last (writeSeveral()).
  std::vector<std::string> hadBefore{};
  // What the row shows of a value, where that is only a part of it.
  std::function<std::string(const std::string&)> part{};
};

namespace {

constexpr float kLabelWidth = 112.0F;
constexpr float kIndent = 12.0F;
constexpr const char* kMixed = "\xE2\x80\x93";  // U+2013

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

// A vec4 that holds a color: marked as one on the type it belongs to (markColors; the
// engine marks its own), else by its name (color, tint) for undescribed habits.
bool colorField(flecs::entity type, std::string_view name, flecs::entity owner) {
  if (type != type.world().component<glm::vec4>()) {
    return false;
  }
  if (isColorMember(owner, name)) {
    return true;
  }
  const std::string n = detail::lowerAscii(std::string{name});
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
    case Editor::Enum:
      return std::string{unquoted(json)};
    case Editor::Text:
      return stringFromJson(app, json).value_or(std::string{json});
    case Editor::Color: {
      const std::optional<glm::vec4> color = parseJson<glm::vec4>(app, json);
      return color ? colorToHex(*color, color->a < 1.0F) : std::string{json};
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
      const std::string_view path = unquoted(json);
      if (path.empty() || path == "#0" || path == "0") {
        return "none";
      }
      const flecs::entity entity = app.lookup(std::string{path}.c_str());
      return alive(entity) ? entityLabel(entity) : std::string{path} + " (gone)";
    }
    case Editor::Struct:
    case Editor::Json:
      break;
  }
  return std::string{json};
}

std::string presentSize(const SizeRule& rule) {
  switch (rule.kind) {
    case SizeRule::Kind::Fit:
      return "fit";
    case SizeRule::Kind::Fixed:
      return compactNumber(rule.value) + " px";
    case SizeRule::Kind::Grow:
      return rule.value == 1.0F ? "grow" : "grow " + compactNumber(rule.value);
    case SizeRule::Kind::Percent:
      return compactNumber(rule.value) + " %";
  }
  return {};
}

// A value of `type`, the member `name` of `owner`, on one line.
PresentedValue presentLine(const flecs::world& app, flecs::entity type, std::string_view name, flecs::entity owner,
                           std::string_view json) {
  if (const OptionalType* optional = type.try_get<OptionalType>()) {
    const std::string inner = optionalValue(json);
    return inner.empty() ? PresentedValue{.text = "unset"} : presentLine(app, app.entity(optional->value), name, owner, inner);
  }
  if (type == app.component<SizeRule>()) {
    if (const std::optional<SizeRule> rule = parseJson<SizeRule>(app, json)) {
      return {.text = presentSize(*rule)};
    }
  }
  const Editor kind = editorFor(type, name, owner);
  if (kind == Editor::Struct) {
    std::string line;
    for (const FieldInfo& member : fieldsOf(type)) {
      const std::optional<std::string> part = memberJson(app, type, json, member.name);
      line += (line.empty() ? "" : ", ") + std::string{member.name} + ": " +
              (part ? presentLine(app, member.type, member.name, type, *part).text : std::string{"?"});
    }
    return {.text = line};
  }
  PresentedValue shown{.text = presentValue(app, type, kind, json)};
  if (kind == Editor::Text) {
    shown.text = "\"" + shown.text + "\"";  // an empty one, and spaces at its ends, can be seen
  } else if (kind == Editor::Color) {
    shown.color = parseJson<glm::vec4>(app, json);
  }
  return shown;
}

}  // namespace

PresentedValue presentField(flecs::entity component, std::string_view field, std::string_view json) {
  const flecs::world app = component.world();
  flecs::entity owner = component;
  flecs::entity type = component;
  std::string_view name;
  for (std::string_view rest = field; !rest.empty();) {
    const std::size_t dot = rest.find('.');
    name = rest.substr(0, dot);
    rest = dot == std::string_view::npos ? std::string_view{} : rest.substr(dot + 1);
    const std::vector<FieldInfo> members = fieldsOf(type);
    const auto member = std::ranges::find_if(members, [name](const FieldInfo& m) { return m.name == name; });
    if (member == members.end()) {
      return {.text = std::string{json}};
    }
    owner = type;
    type = member->type;
  }
  return presentLine(app, type, name, owner, json);
}

namespace {

// What stands before the numbers of a small vector: x and y, but the sides and corners where
// that is what they are (LayoutContainer::padding is left, top, right, bottom).
std::vector<std::string> memberLetters(flecs::entity type, std::string_view name) {
  if (type.id() == type.world().component<glm::vec4>().id()) {
    if (name == "padding" || name == "slices" || name == "uv") {
      return {"L", "T", "R", "B"};
    }
    if (name == "cornerRadii") {
      return {"TL", "TR", "BR", "BL"};
    }
  }
  std::vector<std::string> letters;
  for (const FieldInfo& member : fieldsOf(type)) {
    letters.push_back(member.name);
  }
  return letters;
}

// The same for the tooltip: "L" is not said there.
std::string memberTip(const std::string& letter, const std::string& member) {
  static constexpr std::array<std::pair<std::string_view, std::string_view>, 8> kNames{
      {{"L", "left"}, {"T", "top"}, {"R", "right"}, {"B", "bottom"}, {"TL", "top left"}, {"TR", "top right"}, {"BR", "bottom right"}, {"BL", "bottom left"}}};
  for (const auto& [shortName, longName] : kNames) {
    if (shortName == letter) {
      return std::string{longName};
    }
  }
  return member;
}

}  // namespace

FieldEditors::FieldEditors(UndoStack& history, int& writes, float textSize)
    : history_(history), writes_(writes), size_(textSize) {}

FieldEditors::~FieldEditors() = default;

void FieldEditors::reset(flecs::entity target, std::vector<flecs::entity> others) {
  rows_.clear();
  target_ = target;
  others_ = std::move(others);
}

namespace {

// Where the bytes of a field lie in its component, when they are all there is to compare: a
// number, a bool, an enum or a struct of numbers.
struct PlainField {
  std::size_t offset{0};
  std::size_t size{0};
};
std::optional<PlainField> plainField(flecs::entity entity, const FieldAccess& access) {
  const flecs::world world = access.component.world();
  // Only looked at: nothing is written through it.
  void* value = const_cast<void*>(ecs_get_id(world, entity, access.component));  // NOLINT(cppcoreguidelines-pro-type-const-cast)
  const ecs_type_info_t* whole = ecs_get_type_info(world, access.component);
  if (value == nullptr || whole == nullptr || access.optionalOf != 0) {
    return std::nullopt;
  }
  const std::optional<ValueLocation> at = locateMember(world, access.component, value, access.field);
  if (!at) {
    return std::nullopt;
  }
  const flecs::entity type = world.entity(at->type);
  const EcsPrimitive* primitive = type.try_get<EcsPrimitive>();
  const bool plain = (primitive != nullptr && (primitive->kind == EcsBool || numeric(primitive->kind))) || type.has<EcsEnum>() ||
                     type == world.component<glm::vec4>() || type == world.component<glm::vec2>();
  const ecs_type_info_t* info = ecs_get_type_info(world, at->type);
  const auto offset = static_cast<const char*>(at->pointer) - static_cast<const char*>(value);
  if (!plain || info == nullptr || offset < 0 || offset + info->size > whole->size) {
    return std::nullopt;
  }
  return PlainField{.offset = static_cast<std::size_t>(offset), .size = static_cast<std::size_t>(info->size)};
}

}  // namespace

bool FieldEditors::differs(const Row& row, const std::string& json) const {
  const flecs::world world = row.access.component.world();
  const std::optional<PlainField> plain = plainField(target_, row.access);
  const void* first = plain ? ecs_get_id(world, target_, row.access.component) : nullptr;
  const std::string shown = row.part ? row.part(json) : json;
  return std::ranges::any_of(others_, [&](flecs::entity other) {
    if (!other.is_alive()) {
      return false;
    }
    // Hundreds of entities: most values are the same, and reading them as JSON takes long.
    if (first != nullptr) {
      const void* value = ecs_get_id(world, other, row.access.component);
      if (value != nullptr && std::memcmp(static_cast<const char*>(first) + plain->offset,
                                          static_cast<const char*>(value) + plain->offset, plain->size) == 0) {
        return false;
      }
    }
    const std::optional<std::string> value = row.access.read(other);
    return value && (row.part ? row.part(*value) : *value) != shown;
  });
}

void FieldEditors::refresh(bool compare) {
  for (const std::unique_ptr<Row>& row : rows_) {
    std::optional<std::string> value = row->access.read(target_);
    if (value && compare && !others_.empty()) {
      if (const bool mixed = differs(*row, *value); mixed != row->mixed) {
        row->mixed = mixed;
        row->shown.reset();
      }
    }
    if (value && value != row->shown && row->show(*value)) {
      row->shown = std::move(value);
    }
  }
}

flecs::entity FieldEditors::editor(flecs::entity component, std::string_view path) const {
  for (const std::unique_ptr<Row>& row : rows_) {
    if (row->access.component == component && row->path == path) {
      return row->editor;
    }
  }
  return {};
}

flecs::entity FieldEditors::fieldRow(flecs::entity parent, const std::string& name, int depth) {
  const float indent = kIndent * static_cast<float>(depth);
  const flecs::entity row = spawn(
      parent, LayoutContainer{.direction = LayoutDirection::Row, .padding = {indent, 0, 0, 0}, .gap = 6, .align = LayoutAlign::Center});
  const flecs::entity label = makeLabel(row, name, size_, ThemeColor::TextDim);
  label.set<LayoutItem>({SizeRule::fixed(kLabelWidth - indent), SizeRule::fit()});
  label.ensure<TextVisual>().wrap = true;
  return spawn(row, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center, .wrap = true},
               LayoutItem{SizeRule::grow(), SizeRule::fit()});
}

flecs::entity FieldEditors::labelOf(flecs::entity values) {
  flecs::entity label;
  values.parent().children([&](flecs::entity child) { label = label.is_valid() ? label : child; });
  return label;
}

flecs::entity FieldEditors::add(flecs::entity parent, const FieldAccess& access, const std::string& name, flecs::entity type,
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
    return row;
  }
  if (editorFor(type, name, owner) == Editor::Struct && access.optionalOf == 0) {
    const flecs::entity caption = fieldRow(parent, name, depth);  // its members below
    for (const FieldInfo& member : fieldsOf(type)) {
      FieldAccess part = access;
      part.field = joined(access.field, member.name);
      add(parent, part, member.name, member.type, type, depth + 1);
    }
    return caption;
  }
  const flecs::entity row = fieldRow(parent, name, depth);
  addEditor(row, parent, access, type, name, owner);
  return row;
}

void FieldEditors::addEditor(flecs::entity row, flecs::entity below, const FieldAccess& access, flecs::entity type,
                            const std::string& name, flecs::entity owner) {
  switch (editorFor(type, name, owner)) {
    case Editor::Bool: checkbox(row, access, joined(access.field, access.member)); break;
    case Editor::Number: number(row, access, type, 88.0F); break;
    case Editor::Enum: dropdown(row, access, type); break;
    case Editor::Text: text(row, access); break;
    case Editor::Color: color(row, below, access); break;
    case Editor::Inline: {
      const std::vector<std::string> letters = memberLetters(type, name);
      std::size_t at = 0;
      for (const FieldInfo& member : fieldsOf(type)) {
        const std::string& letter = letters[at++];
        FieldAccess part = access;
        if (access.optionalOf != 0) {
          part.member = joined(access.member, member.name);
        } else {
          part.field = joined(access.field, member.name);
        }
        // Together, so that no line ends between them; four fit in a row of the default window.
        const flecs::entity both = spawn(row, rowLayout(3));
        makeLabel(both, letter, std::round(size_ * 0.85F), ThemeColor::TextDim).add<MemberLetter>();
        number(both, part, member.type, letter.size() > 1 ? 46.0F : 52.0F).editor.set<Tooltip>({.text = memberTip(letter, member.name)});
      }
      break;
    }
    case Editor::Struct:
    case Editor::Entity:
    case Editor::Json: json(row, access); break;
  }
}

// What the engine computes, shown as the editors would show it, without editing: numbers
// as numbers, vectors as their numbers, enums by name, colors as a swatch, structs as their
// members; JSON only for what has no simpler form (lists, entities).
void FieldEditors::addReadOnly(flecs::entity parent, const FieldAccess& access, const std::string& name,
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
        makeSwatch(row).set<FieldEditor>({access.component.id(), access.field});
    const flecs::entity hex = makeLabel(row, "", size_, ThemeColor::Text);
    hex.ensure<TextVisual>().features = "tnum";
    Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = access.field, .editor = swatch, .show = {}, .shown = {}}));
    r.show = [swatch, hex, app, &r](const std::string& json) {
      if (const std::optional<glm::vec4> color = parseJson<glm::vec4>(app, json)) {
        setSwatchColor(swatch, *color);
        setText(hex, r.mixed ? kMixed : colorToHex(*color, color->a < 1.0F));
      }
      return true;
    };
    return;
  }
  addReadOnlyLine(parent, access, access.field, name, depth,
                  [app, type, kind](const std::string& json) { return presentValue(app, type, kind, json); });
}

FieldEditors::Row& FieldEditors::addReadOnlyLine(flecs::entity parent, const FieldAccess& access, const std::string& path,
                                                 const std::string& name, int depth,
                                                 std::function<std::string(const std::string&)> present) {
  const flecs::entity row = fieldRow(parent, name, depth);
  const flecs::entity value = spawn(row, TextVisual{.size = size_, .features = "tnum", .wrap = true},
                                    Themed{.text = ThemeColor::Text}, LayoutItem{SizeRule::grow(), SizeRule::fit()},
                                    FieldEditor{access.component.id(), path});
  Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = path, .editor = value, .show = {}, .shown = {}}));
  r.show = [value, present = std::move(present), &r](const std::string& json) {
    setText(value, r.mixed ? kMixed : present(json));
    return true;
  };
  return r;
}

void FieldEditors::addTransformParts(flecs::entity parent, const FieldAccess& access) {
  const flecs::world app = access.component.world();
  const auto parts = [app](const std::string& json) {
    return decomposeAffine2D(parseJson<glm::mat3>(app, json).value_or(glm::mat3{1.0F}));
  };
  const auto line = [&](const char* name, const std::function<std::string(const std::string&)>& present) {
    addReadOnlyLine(parent, access, name, name, 0, present).part = present;
  };
  line("position", [parts](const std::string& json) {
    const glm::vec2 p = parts(json).translation;
    return compactNumber(p.x) + ", " + compactNumber(p.y);
  });
  line("rotation", [parts](const std::string& json) {
    return compactNumber(glm::degrees(parts(json).rotation)) + "\xC2\xB0";  // degree sign
  });
  line("scale", [parts](const std::string& json) {
    const glm::vec2 s = parts(json).scale;
    return compactNumber(s.x) + ", " + compactNumber(s.y);
  });
}

FieldEditors::Row& FieldEditors::keep(std::unique_ptr<Row> row) {
  rows_.push_back(std::move(row));
  return *rows_.back();
}

FieldEditors::Row& FieldEditors::number(flecs::entity row, const FieldAccess& access, flecs::entity type, float width) {
  const ecs_primitive_kind_t kind = type.get<EcsPrimitive>().kind;
  const bool real = realKind(kind);
  const std::string path = joined(access.field, access.member);
  const flecs::entity editor =
      spawn(row,
            NumberField{.min = unsignedKind(kind) ? 0.0 : -std::numeric_limits<double>::infinity(),
                        .step = real ? 0.0 : 1.0,
                        .decimals = real ? 2 : 0,
                        .buttons = false,
                        .scrub = true,
                        .width = width,
                        .textSize = size_},
            FieldEditor{access.component.id(), path});
  Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = path, .editor = editor, .show = {}, .shown = {}}));
  editor.observe<ValueChanged>([this, &r, real](ValueChanged& changed) {
    if (std::isnan(changed.value)) {  // MixedNumber: Escape ended the drag
      takeBack(r);
      return;
    }
    write(r, real ? numberJson(changed.value) : std::to_string(std::llround(changed.value)), true);
  });
  r.show = [editor, &r](const std::string& json) {
    if (r.mixed != editor.has<MixedNumber>()) {
      r.mixed ? editor.add<MixedNumber>() : editor.remove<MixedNumber>();
    }
    const std::optional<double> value = numberFromJson(json);
    if (!value) {
      return true;
    }
    if (editor.get<NumberField>().value != *value) {
      editor.ensure<NumberField>().value = *value;
      editor.modified<NumberField>();
    }
    return true;
  };
  return r;
}

FieldEditors::Row& FieldEditors::checkbox(flecs::entity row, const FieldAccess& access, std::string path) {
  const flecs::entity editor = spawn(row, Checkbox{.textSize = size_}, FieldEditor{access.component.id(), path});
  Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = std::move(path), .editor = editor, .show = {}, .shown = {}}));
  editor.observe<Toggled>([this, &r](Toggled& toggled) { write(r, toggled.on ? "true" : "false", false); });
  r.show = [editor, &r](const std::string& json) {
    const bool on = !r.mixed && trimmed(json) == "true";
    const char* label = r.mixed ? kMixed : "";
    if (const Checkbox& box = editor.get<Checkbox>(); box.checked != on || box.label != label) {
      editor.ensure<Checkbox>().checked = on;
      editor.ensure<Checkbox>().label = label;
      editor.modified<Checkbox>();
    }
    return true;
  };
  return r;
}

FieldEditors::Row& FieldEditors::dropdown(flecs::entity row, const FieldAccess& access, flecs::entity type) {
  std::vector<std::string> names;
  type.children([&names](flecs::entity constant) {
    if (constant.has(flecs::Constant) || constant.has(flecs::Constant, flecs::Wildcard)) {  // tag, or (Constant, value)
      names.emplace_back(constant.name().c_str());
    }
  });
  const std::string path = joined(access.field, access.member);
  const flecs::entity editor = spawn(row, Dropdown{.options = names, .textSize = size_, .maxVisible = 10},
                                     LayoutItem{SizeRule::fixed(150), SizeRule::fit()}, FieldEditor{access.component.id(), path});
  Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = path, .editor = editor, .show = {}, .shown = {}}));
  editor.observe<SelectionChanged>([this, &r, names](SelectionChanged& changed) {
    if (changed.index >= 0 && static_cast<std::size_t>(changed.index) < names.size()) {
      write(r, "\"" + names[static_cast<std::size_t>(changed.index)] + "\"", false);
    }
  });
  r.show = [editor, names, &r](const std::string& json) {
    const std::string_view name = unquoted(json);
    const auto found = std::ranges::find(names, name);
    const int index = found != names.end() && !r.mixed ? static_cast<int>(found - names.begin()) : -1;
    const char* placeholder = r.mixed ? kMixed : "";
    if (const Dropdown& list = editor.get<Dropdown>(); list.selected != index || list.placeholder != placeholder) {
      editor.ensure<Dropdown>().selected = index;
      editor.ensure<Dropdown>().placeholder = placeholder;
      editor.modified<Dropdown>();
    }
    return true;
  };
  return r;
}

namespace {
void showText(flecs::entity editor, const std::string& text, bool mixed) {
  const TextField& field = editor.get<TextField>();
  const char* placeholder = mixed ? kMixed : "";
  if (field.text != (mixed ? "" : text) || field.placeholder != placeholder) {
    TextField& changed = editor.ensure<TextField>();
    changed.text = mixed ? "" : text;
    changed.placeholder = placeholder;
    editor.modified<TextField>();
  }
}
}  // namespace

FieldEditors::Row& FieldEditors::text(flecs::entity row, const FieldAccess& access) {
  const std::string path = joined(access.field, access.member);
  const flecs::entity editor = spawn(row, TextField{.textSize = size_}, LayoutItem{SizeRule::grow(), SizeRule::fit()},
                                     FieldEditor{access.component.id(), path});
  Row& r = keep(std::make_unique<Row>(Row{.access = access, .path = path, .editor = editor, .show = {}, .shown = {}}));
  const flecs::world app = access.component.world();
  editor.observe<TextChanged>([this, &r, editor, app] {
    write(r, jsonString(app, editor.get<TextField>().text), true);  // as typed: one undo step per burst
  });
  r.show = [editor, app, &r](const std::string& json) {
    if (editor.has<Focused>()) {
      return false;  // being typed: shown once it loses focus
    }
    if (const std::optional<std::string> value = stringFromJson(app, json)) {
      showText(editor, *value, r.mixed);
    }
    return true;
  };
  return r;
}

FieldEditors::Row& FieldEditors::color(flecs::entity row, flecs::entity below, const FieldAccess& access) {
  const std::string path = joined(access.field, access.member);
  const flecs::entity swatch = compose(makeSwatch(row), Interactive{}, Tooltip{.text = "Pick a color"});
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
    write(r, valueToJson(app, app.component<glm::vec4>(), &changed.color).value_or(""), true);
  });
  r.show = [swatch, hex, picker, app, &r](const std::string& json) {
    const std::optional<glm::vec4> value = parseJson<glm::vec4>(app, json);
    if (!value) {
      return true;
    }
    setSwatchColor(swatch, *value);
    setText(hex, r.mixed ? kMixed : colorToHex(*value, value->a < 1.0F));
    if (picker.get<ColorPicker>().color != *value) {
      picker.ensure<ColorPicker>().color = *value;
      picker.modified<ColorPicker>();
    }
    return true;
  };
  return r;
}

FieldEditors::Row& FieldEditors::json(flecs::entity row, const FieldAccess& access) {
  // The whole field (an optional's value is the optional's here).
  FieldAccess whole = access;
  whole.optionalOf = 0;
  whole.member.clear();
  whole.presence = false;
  const flecs::entity editor = spawn(row, TextField{.textSize = size_}, LayoutItem{SizeRule::grow(), SizeRule::fit()},
                                     FieldEditor{access.component.id(), whole.field},
                                     Tooltip{.text = "JSON; Enter applies"});
  Row& r = keep(std::make_unique<Row>(Row{.access = whole, .path = whole.field, .editor = editor, .show = {}, .shown = {}}));
  const auto apply = [this, &r, editor] {
    if (const std::string& text = editor.get<TextField>().text; !r.mixed || !text.empty()) {
      write(r, text, false);
    }
  };
  editor.observe<TextSubmitted>(apply);
  editor.observe<FocusLost>(apply);
  r.show = [editor, &r](const std::string& json) {
    if (editor.has<Focused>()) {
      return false;
    }
    showText(editor, json, r.mixed);
    return true;
  };
  return r;
}

void FieldEditors::write(Row& row, std::string_view json, bool mergeable) {
  if (!target_.is_alive()) {
    return;
  }
  if (!others_.empty()) {
    writeSeveral(row, json, mergeable);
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
    history_.push("Change " + std::string{access.component.name().c_str()} + "." + row.path,
                  counted<FieldChange>(writes_, target_, access.component, access.field, std::move(*before), std::move(*after)),
                  mergeable);
  }
}

void FieldEditors::writeSeveral(Row& row, std::string_view json, bool mergeable) {
  const FieldAccess& access = row.access;
  std::vector<SeveralChange::Values> values;
  std::vector<std::string> had;
  bool changed = false;
  const auto writeTo = [&](flecs::entity entity) {
    std::optional<std::string> before = entity.is_alive() ? readField(entity, access.component, access.field) : std::nullopt;
    if (!before) {
      return;
    }
    had.push_back(*before);
    (void)access.write(entity, json);
    std::string after = readField(entity, access.component, access.field).value_or(*before);
    changed = changed || after != *before;
    values.push_back({.entity = entity, .before = std::move(*before), .after = std::move(after)});
  };
  writeTo(target_);
  std::ranges::for_each(others_, writeTo);
  row.shown.reset();
  if (std::exchange(row.mixed, false)) {
    row.hadBefore = std::move(had);
  }
  if (!changed) {
    return;
  }
  ++writes_;
  const std::string label = "Change " + std::string{access.component.name().c_str()} + "." + row.path + " of " +
                            std::to_string(values.size()) + " entities";
  history_.push(label, counted<SeveralChange>(writes_, access.component, access.field, std::move(values)), mergeable);
}

void FieldEditors::takeBack(Row& row) {
  const FieldAccess& access = row.access;
  std::vector<SeveralChange::Values> values;
  std::size_t at = 0;
  const auto giveBack = [&](flecs::entity entity) {
    std::optional<std::string> now = entity.is_alive() ? readField(entity, access.component, access.field) : std::nullopt;
    if (!now || at >= row.hadBefore.size()) {
      return;
    }
    const std::string& before = row.hadBefore[at++];
    (void)writeField(entity, access.component, access.field, before);
    values.push_back({.entity = entity, .before = std::move(*now), .after = before});
  };
  giveBack(target_);
  std::ranges::for_each(others_, giveBack);
  row.shown.reset();
  row.hadBefore.clear();
  if (values.empty()) {
    return;
  }
  ++writes_;
  history_.push("Change " + std::string{access.component.name().c_str()} + "." + row.path,
                counted<SeveralChange>(writes_, access.component, access.field, std::move(values)), true);
}

}  // namespace plum::dev
