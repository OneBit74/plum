// SPDX-License-Identifier: MPL-2.0
#include "template_saving.hpp"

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
  if (!result.commentsLeft.empty()) {
    text += "\nComments left beside what was removed:";
  }
  for (const std::string& comment : result.commentsLeft) {
    text += "\n" + comment;
  }
  return report;
}

}  // namespace plum::dev
