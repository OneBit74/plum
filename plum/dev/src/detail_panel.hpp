#pragma once

// The Inspector's detail panel (design note, part F): the components of the selected
// entity of the application's world, one collapsible section each, with an editor per
// described field. Editors follow the application's values every frame (except a text
// being typed); edits, and adding or removing components, are undo steps.

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

#include "plum/core/undo.hpp"
#include "tree_edit.hpp"

namespace plum::dev {

/// On an editor in the Inspector's world: the application's component and the field it
/// edits or shows (dotted: "size.x"; an optional's presence checkbox: the field with "?",
/// "color?"). Tests and tools find editors by it.
struct FieldEditor {
  flecs::entity_t component{0};
  std::string path;
};

/// How a field of an application component is reached: the field itself, or a part of an
/// optional field's value.
struct FieldAccess {
  flecs::entity component;
  std::string field;               // dotted path in the component: what an undo step records
  flecs::entity_t optionalOf{0};   // the field is a std::optional of this type
  std::string member;              // optional: a dotted path inside its value ("": the value)
  bool presence{false};            // optional: whether it has a value (JSON true/false)

  /// The value as JSON (an unset optional's value: the type's default); nullopt when the
  /// entity lacks the component or the field is not described.
  [[nodiscard]] std::optional<std::string> read(flecs::entity entity) const;
  /// Writes `json` with writeField() (an optional's part: the whole optional, with this
  /// part changed). Returns whether it was written.
  bool write(flecs::entity entity, std::string_view json) const;
};

class DetailPanel {
 public:
  /// Builds the panel as a child of `parent` (in the Inspector's world). Edits go onto
  /// `history`; `writes` counts every change the panel and its undo steps make to the
  /// application's world (the Inspector then lays the application out again). A click on
  /// an ancestor in the breadcrumb calls `select` with it, one on "Edit template" with the
  /// template's entity. `editor` reverts overrides.
  DetailPanel(flecs::entity parent, UndoStack& history, StructureEditor& editor, int& writes, float textSize,
              std::function<void(flecs::entity)> select);
  DetailPanel(const DetailPanel&) = delete;
  DetailPanel& operator=(const DetailPanel&) = delete;
  DetailPanel(DetailPanel&&) = delete;
  DetailPanel& operator=(DetailPanel&&) = delete;
  ~DetailPanel();

  /// Shows `entity` (of the application's world; invalid: nothing).
  void show(flecs::entity entity);
  /// Once per frame, before the Inspector's update: rebuilds the sections when the entity
  /// gained or lost components, and brings the editors up to the application's values.
  void refresh();

  /// The editor of `path` of `component` (see FieldEditor); invalid when not shown.
  [[nodiscard]] flecs::entity editor(flecs::entity component, std::string_view path) const;
  /// The panel's area.
  [[nodiscard]] flecs::entity panel() const { return panel_; }
  /// The "Add component" dropdown (invalid while nothing is shown).
  [[nodiscard]] flecs::entity addDropdown() const { return add_; }
  /// A component section's header row (a click folds the section) and remove button.
  [[nodiscard]] flecs::entity sectionHeader(flecs::entity component) const;
  [[nodiscard]] flecs::entity removeButton(flecs::entity component) const;
  /// For an entity of an instance: the button that gives a field its template's value again
  /// (hidden while it has it), and those for the whole entity.
  [[nodiscard]] flecs::entity revertButton(flecs::entity component, std::string_view field) const;
  [[nodiscard]] flecs::entity revertAllButton() const { return revertAll_; }
  [[nodiscard]] flecs::entity editTemplateButton() const { return editTemplate_; }
  [[nodiscard]] flecs::entity undoButton() const { return undo_; }
  [[nodiscard]] flecs::entity redoButton() const { return redo_; }
  /// The breadcrumb's button for `ancestor` of the shown entity (invalid: not shown).
  [[nodiscard]] flecs::entity crumb(flecs::entity ancestor) const;

  struct Row;
  struct Section;

 private:
  void build();
  void buildCrumbs();
  // Which template the entity belongs to, and which of its fields are its own.
  void showOrigin();
  void revertAll();
  void addSection(flecs::entity component);
  // `owner`: the described type the member belongs to (the component, or a struct inside it).
  void addField(flecs::entity parent, const FieldAccess& access, const std::string& name, flecs::entity type,
                flecs::entity owner, int depth);
  void addReadOnly(flecs::entity parent, const FieldAccess& access, const std::string& name, flecs::entity type,
                   flecs::entity owner, int depth);
  // A WorldTransform2D's matrix as the position, rotation and scale it places with.
  void addTransformParts(flecs::entity parent, const FieldAccess& access);
  // A read-only line for a field; `present` turns its JSON into the text shown.
  void addReadOnlyLine(flecs::entity parent, const FieldAccess& access, const std::string& path, const std::string& name,
                       int depth, std::function<std::string(const std::string&)> present);
  // Editors: each makes its entities inside `row` and returns the Row that keeps it current.
  Row& number(flecs::entity row, const FieldAccess& access, flecs::entity type, float width);
  Row& checkbox(flecs::entity row, const FieldAccess& access, std::string path);
  Row& dropdown(flecs::entity row, const FieldAccess& access, flecs::entity type);
  Row& text(flecs::entity row, const FieldAccess& access);
  Row& color(flecs::entity row, flecs::entity below, const FieldAccess& access);
  Row& json(flecs::entity row, const FieldAccess& access);
  void addEditor(flecs::entity row, flecs::entity below, const FieldAccess& access, flecs::entity type,
                 const std::string& name, flecs::entity owner);
  [[nodiscard]] flecs::entity fieldRow(flecs::entity parent, const std::string& name, int depth);
  Row& keep(std::unique_ptr<Row> row);
  // Writes a row's field and records the change as an undo step.
  void write(Row& row, std::string_view json, bool mergeable);
  void addComponent(flecs::entity component);
  void removeComponent(flecs::entity component);

  UndoStack& history_;
  StructureEditor& editor_;
  int& writes_;
  float size_;
  flecs::entity panel_;
  flecs::entity title_;
  flecs::entity crumbs_;  // the shown entity's ancestors (buttons) and itself
  std::vector<flecs::entity_t> crumbChain_;  // what crumbs_ shows, from the top
  std::vector<std::pair<flecs::entity_t, flecs::entity>> crumbButtons_;
  std::function<void(flecs::entity)> select_;
  flecs::entity undo_;
  flecs::entity redo_;
  flecs::entity origin_;      // the line about the template
  flecs::entity originText_;
  flecs::entity problems_;    // what keeps the template's behaviors from running
  flecs::entity editTemplate_;
  flecs::entity revertAll_;
  // A top-level field of an editable component: its name's label and its Revert button.
  struct Mark {
    flecs::entity component;
    std::string field;
    flecs::entity label;
    flecs::entity revert;
  };
  std::vector<Mark> marks_;
  flecs::entity topRow_;  // the row the last top-level field got
  flecs::entity scroll_;
  flecs::entity content_;  // rebuilt for each entity and each change of its components
  flecs::entity add_;
  flecs::entity target_;                // in the application's world
  const void* targetTable_{nullptr};    // its archetype when the sections were built
  bool built_{false};
  std::vector<std::unique_ptr<Row>> rows_;
  std::vector<std::unique_ptr<Section>> sections_;
  std::set<flecs::entity_t> folded_;    // components whose sections are folded (kept between entities)
  std::vector<flecs::entity_t> addable_;  // the Add dropdown's components, in its order
};

}  // namespace plum::dev
