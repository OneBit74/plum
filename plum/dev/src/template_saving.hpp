// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>
#include <string>
#include <vector>

#include <flecs.h>

#include "plum/dev/template_files.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/widgets.hpp"
#include "tree_edit.hpp"

namespace plum::dev {

/// What came of saving a template, for the panels that have a Save button.
struct SaveReport {
  SaveStatus status{SaveStatus::Failed};
  std::string text;  // for people: the file, or what would be lost
  /// Refused: entities without a part name that nameAndSave() can give one, as their
  /// template's file can keep it.
  std::vector<UnnamedPart> unnamed{};
};

/// Saves `templ` to its file (saveTemplate()); `force`: although something is lost.
[[nodiscard]] SaveReport saveAndReport(flecs::entity templ, bool force);

/// Gives `parts` a part name, as one undo step, saves the templates they are in and then
/// `templ`, unless one of the others could not be saved.
[[nodiscard]] SaveReport nameAndSave(StructureEditor& editor, flecs::entity templ, const std::vector<UnnamedPart>& parts);

/// "Save anyway" and "Name parts": what can be done about a refused save. Hidden without one.
class SaveButtons {
 public:
  SaveButtons() = default;
  /// Puts them in `parent`. `names`: the style of "Name parts"; the actions are for a click.
  SaveButtons(flecs::entity parent, const ButtonStyle& style, const ButtonStyle& names, std::function<void()> saveAnyway,
              std::function<void()> nameParts);

  void show(const SaveReport& report);
  void hide();
  /// What nameAndSave() is to name: the last report's.
  [[nodiscard]] const std::vector<UnnamedPart>& unnamed() const { return unnamed_; }

 private:
  flecs::entity saveAnyway_;
  flecs::entity nameParts_;
  std::vector<UnnamedPart> unnamed_;
};

/// Whether `templ` has a file in a folder that is followed (template_files.cpp).
[[nodiscard]] bool hasWatchedFile(flecs::entity templ);

}  // namespace plum::dev
