// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <string>
#include <vector>

#include <flecs.h>

#include "plum/ecs/template_folder.hpp"

namespace acme::rating {

/// A row of stars to click. Arrow keys, Home and End change it while it has the focus. The
/// user's changes emit plum::ValueChanged; plum::bind(e, &Rating::value, state) works too.
struct Rating {
  int value{0};
  int max{5};
};

struct Config {
  /// Where star.png and star@2x.png are: absolute, or relative to the program's assets.
  /// Empty: in the library's source directory.
  std::string assets{};
};

/// Makes the widget known to `world`: call it once, after the UiSystem is made and before the
/// first rating (again does nothing). Returns the template files that made no template.
std::vector<plum::TemplateProblem> install(const flecs::world& world, const Config& config = {});

/// A rating in `parent`: an instance of the template "acme-rating/Rating".
flecs::entity makeRating(flecs::entity parent, Rating rating = {});

}  // namespace acme::rating
