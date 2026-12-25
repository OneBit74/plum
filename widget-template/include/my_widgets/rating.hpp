#pragma once

#include <vector>

#include <flecs.h>

#include "plum/ecs/template_folder.hpp"

namespace my_widgets {

/// A row of stars to click. The arrow keys, Home and End change it while it has the focus. The
/// user's changes emit plum::ValueChanged; plum::bind(e, &Rating::value, state) works too.
struct Rating {
  int value{0};
  int max{5};
};

/// Makes the library's widgets known to `world`: call it after the UiSystem is made and before
/// the first widget. Calling it again changes nothing. Returns what is wrong with the library's
/// template files: nothing, unless they were changed.
std::vector<plum::TemplateProblem> install(const flecs::world& world);

/// The library's template files, for plum::dev::watchTemplates() while working on them.
const plum::TemplateFolder& templates();

/// A rating in `parent`: an instance of the template "my-widgets/Rating".
flecs::entity makeRating(flecs::entity parent, Rating rating = {});

}  // namespace my_widgets
