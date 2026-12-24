// SPDX-License-Identifier: MPL-2.0
#pragma once

// Template files edited while the application runs (template_file.hpp, template_folder.hpp):
// a changed file changes the running template and its instances, and a template changed in
// the application is saved back to its file in the source tree.
//
//     for (const plum::TemplateProblem& p : plum::defineTemplates(world, my_app_templates())) { ... }
//     plum::dev::watchTemplates(world, my_app_templates());
//     ...
//     plum::dev::saveTemplate(card);
//
// Only in builds with dev tools (PLUM_DEV_TOOLS) that know the folder, not on the web;
// elsewhere the functions do nothing and the templates are the compiled ones.

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <flecs.h>

#include "plum/ecs/template_folder.hpp"

namespace plum::dev {

/// A template file taken into the running application, or why it was not.
struct TemplateReload {
  std::string file;     // relative to the folder
  int line{0};          // of the error; 0: none, or not known
  std::string error;    // empty: the template is as the file says
  /// The template had changes that were not saved; the file replaced them.
  bool replacedChanges{false};
};

struct TemplateWatchConfig {
  /// How often the files' times are looked at (by a thread of its own; the application may
  /// sleep). A change is taken once the file stayed the same for one interval.
  std::chrono::milliseconds interval{200};
  /// Called on the UI thread for every changed file; empty: a line on stderr.
  std::function<void(const TemplateReload&)> reloaded{};
};

enum class SaveStatus : std::uint8_t {
  Saved,
  Unchanged,  // the file says what the template is: not written
  Refused,    // see TemplateSave::reasons; SaveOptions::force saves nevertheless
  Failed,     // not written, also not by force
};

struct TemplateSave {
  SaveStatus status{SaveStatus::Failed};
  std::string file;                  // relative to the folder; empty when there is none
  std::vector<std::string> reasons;  // refused, failed; saved by force: what was lost
  /// Saved: comments that stand beside something the template no longer has. They stay in the
  /// file; whether they still say something is for a person to see.
  std::vector<std::string> commentsLeft{};
  /// Saved: the folder that was made for the template's group. The program does not know it
  /// yet: it has to define it (defineTemplates(world, folder, group)), or the file is not
  /// read in the next run. Empty: none was made.
  std::string newFolder{};
};

struct SaveOptions {
  /// Save although something is lost: comments inside what was removed, what files cannot
  /// hold (TemplateText::lost), a change of the file that was not taken.
  bool force{false};
};

#if PLUM_DEV_TOOLS

/// Takes the files of `folder` as they are in the source tree now, then follows them: a
/// changed file updates its template (updateTemplate(): instances keep their overrides), a
/// new one makes a template. A file with an error leaves its template as it is and is tried
/// again when any file changes; a deleted one leaves its template. Changes are taken at the
/// start of UiSystem::update and wake a sleeping loop (setUiWakeup()). Call it after
/// defineTemplates(), outside event handlers; again for the same folder: a new
/// configuration. Ends with the world.
void watchTemplates(const flecs::world& world, const TemplateFolder& folder, TemplateWatchConfig config = {});

/// Writes `templ` to the file it came from, if it was changed since; a template without a
/// file gets one in the first watched folder ("GalleryCard": gallery_card.plum), which the
/// next build compiles in. That of a template group (template_groups.hpp) goes into the
/// group's folder; a group without one gets one beside the first ("templates_fantasy"; see
/// TemplateSave::newFolder), which is watched from then on. Templates in it are written as
/// the regular ones, whatever a group shows. Only the parts of the text that changed are replaced: comments
/// and formatting stay. The result is read again before it is written; where the changes
/// cannot be placed in the text, the file is written anew. It refuses when something would be
/// lost (see SaveOptions). Outside event handlers.
TemplateSave saveTemplate(flecs::entity templ, const SaveOptions& options = {});

/// Whether `templ` was changed since its file was read or saved, or has no file yet. False
/// while no folder is watched.
[[nodiscard]] bool hasUnsavedChanges(flecs::entity templ);

#else

inline void watchTemplates(const flecs::world& /*world*/, const TemplateFolder& /*folder*/,
                           const TemplateWatchConfig& /*config*/ = {}) {}
inline TemplateSave saveTemplate(flecs::entity /*templ*/, const SaveOptions& /*options*/ = {}) {
  return {.status = SaveStatus::Failed, .file = {}, .reasons = {"this build has no dev tools"}};
}
[[nodiscard]] inline bool hasUnsavedChanges(flecs::entity /*templ*/) { return false; }

#endif

}  // namespace plum::dev
