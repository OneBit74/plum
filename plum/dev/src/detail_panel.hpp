// SPDX-License-Identifier: MPL-2.0
#pragma once

// The Inspector's detail panel (design note, part F): the components of the selected
// entity of the application's world, one collapsible section each, with an editor per
// described field; below them a section with the tags and one with what the engine
// computes. Editors follow the application's values every frame (except a text being
// typed); edits, and adding or removing components, are undo steps.

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

#include "plum/core/undo.hpp"
#include "plum/ecs/templates.hpp"
#include "behavior_parts.hpp"
#include "field_editors.hpp"
#include "panel_parts.hpp"
#include "selection_trail.hpp"
#include "template_saving.hpp"
#include "template_uses_panel.hpp"
#include "tree_edit.hpp"

namespace plum::dev {

class DetailPanel;

/// What a detail panel asks the Inspector to do.
struct DetailActions {
  std::function<void(const Selection&)> select{};
  /// An instance was chosen in the panel's list of them (its pointedOut()).
  std::function<void(const DetailPanel*)> pointOut{};
  PinButton pin{};
};

class DetailPanel {
 public:
  /// Builds the panel as a child of `parent` (in the Inspector's world). Edits go onto
  /// `history`; `writes` counts every change the panel and its undo steps make to the
  /// application's world (the Inspector then lays the application out again). A click on
  /// an ancestor in the breadcrumb selects it, one on "Edit template" with the
  /// template's entity, the arrow buttons what `trail` has there (null: no buttons). `editor` reverts and applies what an
  /// instance does differently.
  DetailPanel(flecs::entity parent, UndoStack& history, SelectionTrail* trail, StructureEditor& editor, int& writes, float textSize,
              DetailActions actions);
  DetailPanel(const DetailPanel&) = delete;
  DetailPanel& operator=(const DetailPanel&) = delete;
  DetailPanel(DetailPanel&&) = delete;
  DetailPanel& operator=(DetailPanel&&) = delete;
  ~DetailPanel();

  /// Shows an entity of the application's world, or several: the components all of them have,
  /// with "–" where their values differ; an edit is for all. Nothing for an invalid one.
  void show(const Selection& selection);
  /// The current one of several.
  [[nodiscard]] flecs::entity shown() const { return target_; }
  [[nodiscard]] Selection shownAll() const { return {target_, others_}; }
  /// Once per frame, before the Inspector's update: rebuilds the sections when the entity
  /// gained or lost components, and brings the editors up to the application's values.
  /// `seconds`: the frame's time (the template and what an instance does differently are
  /// looked at after an edit, else about twice a second).
  void refresh(double seconds);

  /// The instance of the shown template chosen in the list of them; invalid: none.
  [[nodiscard]] flecs::entity pointedOut() const { return uses_->pointedOut(); }

  /// The editor of `path` of `component` (see FieldEditor); invalid when not shown.
  /// "aliases.value" of Behaviors: the list of what its behaviors' part "value" can be.
  [[nodiscard]] flecs::entity editor(flecs::entity component, std::string_view path) const;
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
  /// The buttons beside those, which give the template the entity's values.
  [[nodiscard]] flecs::entity applyButton(flecs::entity component, std::string_view field) const;
  [[nodiscard]] flecs::entity applyAllButton() const { return applyAll_; }
  /// The rows of "Changes to ..." (an instance's root or a variant), or of what an entity
  /// of an instance lacks: what each says, and its Revert, Remove or Restore button and
  /// the one that passes it on to the template (`problem`: why it cannot be, see applyProblem()).
  struct ChangeRow {
    TemplateChange change;
    std::string text;
    std::optional<glm::vec4> color;  // the field's value, when it is a color
    std::string problem;
    flecs::entity button;
    flecs::entity apply;
  };
  [[nodiscard]] const std::vector<ChangeRow>& changeRows() const { return changeRows_; }
  [[nodiscard]] flecs::entity editTemplateButton() const { return editTemplate_; }
  /// What says that something else counts instead of a field (overrideOf()); a click on it goes to
  /// the section of the component that does. Invalid while the field itself counts.
  [[nodiscard]] flecs::entity overrideNote(flecs::entity component, std::string_view field) const;
  /// The breadcrumb's button for `ancestor` of the shown entity (invalid: not shown).
  [[nodiscard]] flecs::entity crumb(flecs::entity ancestor) const;

  struct Section;

 private:
  void build();
  void buildCrumbs();
  // Where the arrow buttons lead: their tooltips and look.
  void showTrail();
  // Which template the entity belongs to, and which of its fields are its own.
  void showOrigin();
  // The template that edits here change, or an instance's changes when they are applied; invalid: none.
  [[nodiscard]] flecs::entity savedTemplate() const;
  void save(bool force);
  void nameAndSave();
  void showSaved(const SaveReport& report);
  // The line below the one about the template.
  void notify(const std::string& text, ThemeColor color);
  void revertAll();
  void applyAll();
  // Passes changes on to the template and says which could not be.
  void apply(const std::vector<TemplateChange>& changes);
  // An "Apply" button's look and tooltip: `problem` keeps the change from being applied.
  void showApplicable(flecs::entity button, const TemplateChange& change, const std::string& problem) const;
  // Which fields have no effect, as something else counts instead.
  void showOverrides();
  void goToSection(flecs::entity component);
  void refreshChanges();
  void holdScroll();
  void buildChanges(bool whole);
  [[nodiscard]] std::string changeText(const TemplateChange& change, const std::string& shown) const;  // `shown`: a field's value
  // A header row that folds the body below it; `key` remembers that in folded_.
  Foldable addFoldable(flecs::entity parent, flecs::entity_t key, const std::string& title);
  void addSection(flecs::entity parent, flecs::entity component);
  // The section of the entity's tags, a chip each.
  void addTags(const std::vector<flecs::entity>& tags);
  void addTag(flecs::entity parent, flecs::entity tag);
  // Whether the shown entity is an instance's and its template lacks `component`.
  [[nodiscard]] bool isAddedHere(flecs::entity component) const;
  flecs::entity addRemoveButton(flecs::entity parent, flecs::entity component);
  [[nodiscard]] bool several() const { return !others_.empty(); }
  // Whether the sections no longer fit what the entities have; notes what they have now.
  bool componentsChanged();
  // Whether every shown entity has `component`.
  [[nodiscard]] bool allHave(flecs::id component) const;
  // What the line below the title says of several entities.
  void showSeveral();
  // The nearest entity that all shown ones are inside.
  [[nodiscard]] flecs::entity commonParent() const;

  UndoStack& history_;
  SelectionTrail* trail_;
  StructureEditor& editor_;
  int& writes_;
  float size_;
  flecs::entity panel_;
  flecs::entity title_;
  flecs::entity pin_;
  flecs::entity crumbs_;  // the shown entity's ancestors (buttons) and itself
  std::vector<flecs::entity_t> crumbChain_;  // what crumbs_ shows, from the top
  std::vector<std::string> crumbNames_;
  std::vector<std::pair<flecs::entity_t, flecs::entity>> crumbButtons_;
  DetailActions actions_;
  flecs::entity back_;     // to what was selected before
  flecs::entity forward_;
  flecs::entity origin_;      // the line about the template
  flecs::entity originText_;
  flecs::entity problems_;    // what keeps the template's behaviors from running
  flecs::entity editTemplate_;
  flecs::entity revertAll_;
  flecs::entity applyAll_;
  flecs::entity save_;        // the template to its file, while it has unsaved changes
  flecs::entity saveAnyway_;  // ... although the file would lose something
  flecs::entity nameParts_;   // ... with names for what has none (unnamed_)
  std::vector<UnnamedPart> unnamed_;
  flecs::entity notice_;      // what could not be applied, what came of saving
  // A top-level field of an editable component: its name's label, its Revert and Apply buttons.
  struct Mark {
    flecs::entity component;
    std::string field;
    flecs::entity label;
    flecs::entity revert;
    flecs::entity apply;
  };
  std::vector<Mark> marks_;
  // The row of a top-level field of an editable component, and its note once it needed one.
  struct Overridable {
    flecs::entity component;
    std::string field;
    flecs::entity row;
    flecs::entity note;    // a button
    flecs::entity swatch;
    flecs::entity text;
    flecs::entity by;      // the component that counts instead
  };
  std::vector<Overridable> overridable_;
  flecs::entity computedHeader_;  // of the section around the computed components' ones
  flecs::entity scroll_;
  flecs::entity changes_;  // above the components
  std::vector<ChangeRow> changeRows_;
  std::string changesTitle_;
  // What the template, the marks and the changes were last looked up for, after how many
  // edits, and when.
  flecs::entity lookedFor_;
  int lookedAfter_{-1};
  double lookedAt_{0.0};
  std::unique_ptr<TemplateUsesPanel> uses_;  // below changes_
  // Of both lists when the scroll position was last held, for which entity, and how often
  // the user had folded or unfolded one.
  float listsHeight_{0.0F};
  flecs::entity heldFor_;
  int heldFolds_{0};
  flecs::entity content_;  // rebuilt for each entity and each change of its components
  flecs::entity add_;
  std::string lastTitle_;               // of what was shown last (a pinned panel names what was deleted)
  flecs::entity target_;                // in the application's world
  std::vector<flecs::entity> others_;   // shown with it
  std::vector<const void*> tables_;     // their archetypes when last looked at, target_'s first
  std::vector<flecs::id_t> common_;     // of several: the components all had when the sections were built
  bool built_{false};
  FieldEditors fields_;
  BehaviorPartRows parts_;  // below the fields of Behaviors
  std::vector<std::unique_ptr<Section>> sections_;
  // Components whose sections are folded (kept between entities), and kTagsKey, kComputedKey.
  std::set<flecs::entity_t> folded_;
  std::vector<flecs::entity_t> addable_;  // the Add dropdown's components, in its order
};

}  // namespace plum::dev
