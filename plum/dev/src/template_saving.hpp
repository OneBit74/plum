// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <string>

#include <flecs.h>

#include "plum/dev/template_files.hpp"

namespace plum::dev {

/// What came of saving a template, for the panels that have a Save button.
struct SaveReport {
  SaveStatus status{SaveStatus::Failed};
  std::string text;  // for people: the file, or what would be lost
};

/// Saves `templ` to its file (saveTemplate()); `force`: although something is lost.
[[nodiscard]] SaveReport saveAndReport(flecs::entity templ, bool force);

}  // namespace plum::dev
