// SPDX-License-Identifier: MPL-2.0
#pragma once

// Named themes: the list an application (or the Inspector's Theme panel) offers, and
// switching between them. The Theme singleton (theme.hpp) stays what everything is drawn
// with; a named theme is a value to put there.
//
//     plum::setTheme(world, "Ocean", ocean);  // adds it (or gives it new values)
//     plum::useTheme(world, "Ocean");         // everything themed follows
//     plum::keepThemes(world, settings);      // changed and added themes come back next run

#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

#include "plum/ecs/theme.hpp"
#include "plum/settings/settings_store.hpp"

namespace plum {

struct NamedTheme {
  std::string name;
  Theme theme{};
  /// The template groups enabled while this theme is used (template_groups.hpp), by name.
  std::vector<std::string> templateGroups{};
  bool operator==(const NamedTheme&) const = default;
};

/// The world's named themes: a singleton, there from the start with "Dark" and "Light".
/// Change it with the functions below (they mark it as set, so an
/// `observer<const Themes>().event(flecs::OnSet)` sees every change), or set a list of your
/// own before the first use. Names are unique.
struct Themes {
  std::vector<NamedTheme> list{{"Dark", Theme::dark()}, {"Light", Theme::light()}};
  /// The name last used; see currentTheme for whether it is what is shown.
  std::string used{"Dark"};
  bool operator==(const Themes&) const = default;
};

[[nodiscard]] const Themes& themesOf(const flecs::world& world);
/// The values of the theme called `name`; null when there is none. Valid until the list changes.
[[nodiscard]] const Theme* findTheme(const flecs::world& world, std::string_view name);
/// The name of the theme the world shows: the one last used, or another with the same
/// values. Empty when the application set a Theme that is none of them.
[[nodiscard]] std::string currentTheme(const flecs::world& world);

/// Adds a theme, or gives the one called `name` new values; when that one is shown, the
/// world's Theme follows. False for an empty name.
bool setTheme(const flecs::world& world, std::string_view name, const Theme& theme);
/// Names the template groups (template_groups.hpp) that are enabled while the theme `name` is
/// used; no names: none. A theme of the application's own (`world.set<Theme>()`) goes with the
/// groups of the named one used last. False when there is no such theme.
bool setThemeTemplateGroups(const flecs::world& world, std::string_view name, std::vector<std::string> groups);
/// Shows a named theme: makes it the world's Theme. False when there is none.
bool useTheme(const flecs::world& world, std::string_view name);
/// Changes what is shown: the world's Theme, and the named theme it is (if it is one).
void changeCurrentTheme(const flecs::world& world, const Theme& theme);
/// False when there is no `name`, or `to` is empty or taken.
bool renameTheme(const flecs::world& world, std::string_view name, std::string_view to);
/// Removes a theme; the one after it (else before it) is shown if this one was. False when
/// there is none or it is the last.
bool removeTheme(const flecs::world& world, std::string_view name);

/// Keeps the themes in `store` under `key`: applies what was saved (themes added or changed
/// since, and which one is shown), then saves every change. Call it once, after the
/// application added its own themes (and their template groups): those are the baseline, and one that was not changed
/// is not saved, so new values in the code show up. A theme of the application that was
/// removed or renamed is there again in the next run. `store` must outlive the world.
void keepThemes(const flecs::world& world, SettingsStore& store, std::string key = "themes");

}  // namespace plum
