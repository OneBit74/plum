// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <string>
#include <vector>

#include <flecs.h>

#include "plum/dev/template_files.hpp"
#include "plum/ecs/template_file.hpp"
#include "tree_edit.hpp"

namespace plum::dev {

/// The tooltip of the panels' button for nameAndSave().
inline constexpr const char* kNamePartsTip =
    "Gives the entities without a part name one, in the template they come from, and saves that and this one. "
    "Undo takes the names back; they can be changed like every Part";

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

/// Whether `templ` has a file in a folder that is followed (template_files.cpp).
[[nodiscard]] bool hasWatchedFile(flecs::entity templ);

}  // namespace plum::dev
