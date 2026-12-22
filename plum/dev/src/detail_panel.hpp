#pragma once

// The Inspector's detail panel (design note, part F): the components of the selected
// entity of the application's world, one collapsible section each, with an editor per
// described field; tags and what the engine computes share a section below them. Editors
// follow the application's values every frame (except a text being typed); edits, and
// adding or removing components, are undo steps.

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

#include "plum/core/undo.hpp"
#include "field_editors.hpp"
#include "tree_edit.hpp"

namespace plum::dev {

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
  [[nodiscard]] flecs::entity editor(flecs::entity component, std::string_view path) const {
    return fields_.editor(component, path);
  }
  /// The panel's area.
  [[nodiscard]] flecs::entity panel() const { return panel_; }
  /// The "Add component" dropdown (invalid while nothing is shown).
  [[nodiscard]] flecs::entity addDropdown() const { return add_; }
  /// A component section's header row (a click folds the section; a tag has none) and the
  /// remove button of a component or tag.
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

  struct Section;

 private:
  void build();
  void buildCrumbs();
  // Which template the entity belongs to, and which of its fields are its own.
  void showOrigin();
  void revertAll();
  // A header row that folds the body below it; `key` remembers that in folded_.
  struct Foldable {
    flecs::entity header;
    flecs::entity body;
  };
  Foldable addFoldable(flecs::entity parent, flecs::entity_t key, const std::string& title);
  void addSection(flecs::entity parent, flecs::entity component);
  // The section of the entity's tags (a chip each) and computed components.
  void addTagsAndComputed(const std::vector<flecs::entity>& tags, const std::vector<flecs::entity>& computed);
  void addTag(flecs::entity parent, flecs::entity tag);
  // Whether the shown entity is an instance's and its template lacks `component`.
  [[nodiscard]] bool isAddedHere(flecs::entity component) const;
  flecs::entity addRemoveButton(flecs::entity parent, flecs::entity component);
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
  flecs::entity scroll_;
  flecs::entity content_;  // rebuilt for each entity and each change of its components
  flecs::entity add_;
  flecs::entity target_;                // in the application's world
  const void* targetTable_{nullptr};    // its archetype when the sections were built
  bool built_{false};
  FieldEditors fields_;
  std::vector<std::unique_ptr<Section>> sections_;
  // Components whose sections are folded (kept between entities); 0: tags and computed.
  std::set<flecs::entity_t> folded_;
  std::vector<flecs::entity_t> addable_;  // the Add dropdown's components, in its order
};

}  // namespace plum::dev
