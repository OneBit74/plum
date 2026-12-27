// SPDX-License-Identifier: MPL-2.0
#pragma once

// The Inspector's Templates panel (design note, part M): the application's templates with
// their entities as a tree, and what is done with a whole template: new, variant, duplicate,
// rename, delete, save to its file. The tree's structure editing and the selection are the
// Inspector's (as for the entity tree); the selected entity's details are edited in the
// detail panel, and every instance follows.

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include <flecs.h>

#include "selection_trail.hpp"
#include "template_saving.hpp"
#include "tree_edit.hpp"

namespace plum::dev {

class TemplatePanel {
 public:
  /// Builds the panel in `page` (in the Inspector's world). `select` is called with a
  /// template the panel made, or an invalid entity for one it deleted.
  TemplatePanel(flecs::entity page, StructureEditor& editor, float textSize, std::vector<std::uint64_t> expanded,
                std::function<void(flecs::entity)> select);

  /// Once per frame, before the Inspector's update: the application's templates, with
  /// `selected` marked (its current one's template is what the buttons are for). `writes`: the Inspector's edits so far (what is unsaved is looked
  /// at again after one, else about twice a second; `seconds`: the frame's time).
  void refresh(const flecs::world& app, const Selection& selected, int writes, double seconds);
  /// The selection was made elsewhere: opens its ancestors in the next refresh.
  void reveal() { reveal_ = true; }
  /// A line below the buttons.
  void say(const std::string& text);

  [[nodiscard]] flecs::entity tree() const { return tree_; }
  /// The area around the tree: its context menu is there.
  [[nodiscard]] flecs::entity scroll() const { return scroll_; }
  [[nodiscard]] flecs::entity page() const { return page_; }

  void remove(flecs::entity templ);

 private:
  void refreshTree();
  void findChanges(const flecs::world& app);
  void save(bool force);
  void showSaved(const SaveReport& report);
  void saveAll();
  void renameTo(const std::string& name);
  void addGroupRow(const ButtonStyle& style);
  void refreshGroups(const flecs::world& app);
  void addVersion(bool copy);
  void setInGroup(bool in);
  void renameGroupTo(const std::string& name);
  void openGroups();
  // Whether there is a chosen group (one can go with an undo).
  [[nodiscard]] bool hasGroup() const;

  flecs::entity page_;
  StructureEditor& editor_;
  std::function<void(flecs::entity)> select_;
  flecs::entity name_;  // the selected template's name, a text field
  flecs::entity save_;  // stands out while the selected template is unsaved
  flecs::entity saveAnyway_;
  flecs::entity nameParts_;  // names for what has none (unnamed_), and saves
  std::vector<UnnamedPart> unnamed_;
  flecs::entity status_;
  // What there is for template groups folds away: folded at first where there are none.
  static constexpr flecs::entity_t kGroupsKey = 1;
  std::set<flecs::entity_t> folded_{kGroupsKey};
  bool groupsSeen_{false};
  flecs::entity groupsHeader_;
  flecs::entity groupsTitle_;
  flecs::entity groups_;         // the application's template groups, a Dropdown
  flecs::entity groupRow_;       // what is done with the chosen one; Hidden without
  flecs::entity groupName_;      // a text field
  flecs::entity groupEnabled_;   // a Checkbox
  flecs::entity groupPriority_;  // a NumberField
  flecs::entity inGroup_;        // a Checkbox, for a selected version
  flecs::entity groupProblems_;
  std::vector<flecs::entity> shownGroups_;  // as listed in groups_
  flecs::entity group_;                     // the chosen one, in the application's world
  flecs::entity namedGroup_;                // the group groupName_ shows
  std::string shownGroupName_;
  flecs::entity scroll_;
  flecs::entity tree_;
  flecs::entity root_;      // the application's world, through its templates' scope
  Selection selected_;      // in the application's world
  flecs::entity current_;   // the template holding its current entity
  flecs::entity named_;     // the template name_ shows
  std::string shownName_;
  std::set<flecs::entity_t> unsaved_;
  // Entities of the expanded templates that differ from what they were made from (in a
  // variant or a nested instance), looked at with unsaved_.
  std::set<flecs::entity_t> changed_;
  std::vector<std::uint64_t> seenExpanded_;
  int seenWrites_{-1};
  double lookedAt_{0.0};
  bool reveal_{false};
  bool nameNext_{false};  // the name field takes the focus: a variant was just made
};

}  // namespace plum::dev
