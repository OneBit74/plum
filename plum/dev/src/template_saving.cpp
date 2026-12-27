// SPDX-License-Identifier: MPL-2.0
#include "template_saving.hpp"

#include <algorithm>
#include <utility>

#include "entity_tree.hpp"

namespace plum::dev {

SaveReport saveAndReport(flecs::entity templ, bool force) {
  const TemplateSave result = saveTemplate(templ, {.force = force});
  SaveReport report{.status = result.status, .text = {}};
  std::string& text = report.text;
  switch (result.status) {
    case SaveStatus::Saved:
      text = "Saved to " + result.file;
      break;
    case SaveStatus::Unchanged:
      text = result.file + " is up to date";
      break;
    case SaveStatus::Refused:
      text = "Not saved, " + result.file + " would lose:";
      break;
    case SaveStatus::Failed:
      text = "Not saved:";
      break;
  }
  for (const std::string& reason : result.reasons) {
    text += "\n" + reason;
  }
  std::vector<flecs::entity> withoutFile;
  for (const UnnamedPart& part : result.unnamed) {
    if (const flecs::entity from = templateHolding(part.entity); hasWatchedFile(from)) {
      report.unnamed.push_back(part);
    } else if (!std::ranges::contains(withoutFile, from)) {
      withoutFile.push_back(from);
      const std::string name = templateLabel(from);
      if (from.has<TemplateSource>()) {
        text.append("\nThe files of ").append(name).append(" are not followed: add the Part there");
      } else {
        text.append("\n").append(name).append(" has no file that could keep a part name: add the Part in the code that makes it, or save ");
        text.append(name).append(" first");
      }
    }
  }
  if (!result.commentsLeft.empty()) {
    text += "\nComments left beside what was removed:";
  }
  for (const std::string& comment : result.commentsLeft) {
    text += "\n" + comment;
  }
  return report;
}

SaveReport nameAndSave(StructureEditor& editor, flecs::entity templ, const std::vector<UnnamedPart>& parts) {
  editor.nameParts(parts);
  std::vector<flecs::entity> changed;
  for (const UnnamedPart& part : parts) {
    if (const flecs::entity from = part.entity.is_alive() ? templateHolding(part.entity) : flecs::entity{};
        from.is_valid() && !std::ranges::contains(changed, from)) {
      changed.push_back(from);
    }
  }
  std::string saved;
  for (const flecs::entity from : changed) {
    const SaveReport report = saveAndReport(from, false);
    if (report.status != SaveStatus::Saved && report.status != SaveStatus::Unchanged) {
      // Not Refused: "Save anyway" is about `templ`.
      return {.status = SaveStatus::Failed,
              .text = saved + report.text + "\nSave " + templateLabel(from) + " first, then " + templateLabel(templ)};
    }
    saved += report.text + "\n";
  }
  SaveReport report = saveAndReport(templ, false);
  report.text = saved + report.text;
  return report;
}

}  // namespace plum::dev
