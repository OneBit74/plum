// SPDX-License-Identifier: MPL-2.0
#pragma once

// The detail panel's editors: a row per described field of a component, with the editor its
// flecs meta type calls for (number, checkbox, list, text, color, JSON), or its value as
// text. They follow the application's values; edits are undo steps.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/core/undo.hpp"
#include "field_access.hpp"

namespace plum::dev {

/// On an editor in the Inspector's world: the application's component and the field it
/// edits or shows (dotted: "size.x"; an optional's presence checkbox: the field with "?",
/// "color?"). Tests and tools find editors by it.
struct FieldEditor {
  flecs::entity_t component{0};
  std::string path;
};

/// On the letter before a number of a small vector ("x", "L"): which one it is.
struct MemberLetter {};

/// A field's value as people read it, on one line.
struct PresentedValue {
  std::string text;                  // "164 px", "350, 23", "#7A3C96", "\"Title\""
  std::optional<glm::vec4> color{};  // when it is one: for a swatch
};
/// The value `json` (readField()) of `field`, a dotted path in `component`: numbers without
/// JSON's noise, enums by name, sizes with their unit, strings in quotes, structs as their
/// members. Lists stay JSON.
[[nodiscard]] PresentedValue presentField(flecs::entity component, std::string_view field, std::string_view json);

class FieldEditors {
 public:
  /// Edits go onto `history`; `writes` counts every change to the application's world, those
  /// of the undo steps too.
  FieldEditors(UndoStack& history, int& writes, float textSize);
  FieldEditors(const FieldEditors&) = delete;
  FieldEditors& operator=(const FieldEditors&) = delete;
  FieldEditors(FieldEditors&&) = delete;
  FieldEditors& operator=(FieldEditors&&) = delete;
  ~FieldEditors();

  /// Forgets all rows (their entities are the caller's to delete); the ones added from now on
  /// are for `target`, an entity of the application's world. With `others` they stand for all of
  /// them (each needs the components of the rows): an edit gives every one the value, as one step.
  void reset(flecs::entity target, std::vector<flecs::entity> others = {});
  /// Brings the editors up to the application's values, except a text being typed. `compare`:
  /// looks which values differ between several entities, shown as "–"; without it, what was found
  /// last stays.
  void refresh(bool compare = true);
  /// The editor of `path` of `component` (see FieldEditor); invalid when there is none.
  [[nodiscard]] flecs::entity editor(flecs::entity component, std::string_view path) const;

  /// A row (and rows below it for a struct's members) that edits a field, in the column
  /// `parent`; returns what holds the values, right of the field's name: things put into it go
  /// beside them, or below where they leave no room. `owner`: the described type the member
  /// belongs to (the component, or a struct inside it).
  flecs::entity add(flecs::entity parent, const FieldAccess& access, const std::string& name, flecs::entity type,
                    flecs::entity owner, int depth = 0);
  /// The field's name beside `values`, which add() returned.
  [[nodiscard]] static flecs::entity labelOf(flecs::entity values);
  /// The same without editing.
  void addReadOnly(flecs::entity parent, const FieldAccess& access, const std::string& name, flecs::entity type,
                   flecs::entity owner, int depth = 0);
  /// A WorldTransform2D's matrix as the position, rotation and scale it places with.
  void addTransformParts(flecs::entity parent, const FieldAccess& access);

 private:
  struct Row;

  // A read-only line for a field; `present` turns its JSON into the text shown.
  Row& addReadOnlyLine(flecs::entity parent, const FieldAccess& access, const std::string& path, const std::string& name,
                       int depth, std::function<std::string(const std::string&)> present);
  void addEditor(flecs::entity row, flecs::entity below, const FieldAccess& access, flecs::entity type,
                 const std::string& name, flecs::entity owner);
  // Each makes its entities inside `row` and returns the Row that keeps them current.
  Row& number(flecs::entity row, const FieldAccess& access, flecs::entity type, float width);
  Row& checkbox(flecs::entity row, const FieldAccess& access, std::string path);
  Row& dropdown(flecs::entity row, const FieldAccess& access, flecs::entity type);
  Row& text(flecs::entity row, const FieldAccess& access);
  Row& color(flecs::entity row, flecs::entity below, const FieldAccess& access);
  Row& json(flecs::entity row, const FieldAccess& access);
  [[nodiscard]] flecs::entity fieldRow(flecs::entity parent, const std::string& name, int depth);
  Row& addRow(const FieldAccess& access, std::string path, flecs::entity editor);
  // Writes a row's field and records the change as an undo step.
  void write(Row& row, std::string_view json, bool mergeable);
  void writeSeveral(Row& row, std::string_view json, bool mergeable);
  // Gives every entity back what it had before the edit of a mixed value.
  void takeBack(Row& row);
  // Whether not all entities have `json`, the first one's value, in `row`'s field.
  [[nodiscard]] bool differs(const Row& row, const std::string& json) const;

  UndoStack& history_;
  int& writes_;
  float size_;
  flecs::entity target_;
  std::vector<flecs::entity> others_;  // edited with it
  std::vector<std::unique_ptr<Row>> rows_;
};

}  // namespace plum::dev
