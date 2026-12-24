// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/themes.hpp"
#include "plum/ecs/advanced.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace plum {

namespace {

auto entryOf(auto& themes, std::string_view name) { return std::ranges::find(themes.list, name, &NamedTheme::name); }

// Changes the component where it is, so that a second change in the same event handler
// (where flecs defers set()) builds on the first.
template <typename C>
void change(const flecs::world& world, const auto& edit) {
  edit(world.ensure<C>());
  world.modified<C>();
}

void show(const flecs::world& world, const Theme& theme) {
  change<Theme>(world, [&](Theme& shown) { shown = theme; });
}

// A theme as text: "Window=0.1 0.1 0.1 1;...;textSize=15;...". By name, so a role added in
// a later version keeps its default.
constexpr std::array<std::pair<std::string_view, float Theme::*>, 5> kSizes{{{"textSize", &Theme::textSize},
                                                                             {"smallTextSize", &Theme::smallTextSize},
                                                                             {"titleTextSize", &Theme::titleTextSize},
                                                                             {"windowRadius", &Theme::windowRadius},
                                                                             {"controlRadius", &Theme::controlRadius}}};

std::string encodeTheme(const Theme& theme) {
  std::string text;
  const auto add = [&text](std::string_view name, const std::string& value) {
    text += (text.empty() ? "" : ";") + std::string{name} + "=" + value;
  };
  for (std::size_t i = 0; i < theme.colors.size(); ++i) {
    add(themeColorName(static_cast<ThemeColor>(i)), SettingCodec<glm::vec4>::encode(theme.colors[i]));
  }
  for (const auto& [name, member] : kSizes) {
    add(name, SettingCodec<float>::encode(theme.*member));
  }
  return text;
}

// What cannot be read keeps the value of `theme`.
Theme decodeTheme(std::string_view text, Theme theme) {
  while (!text.empty()) {
    const std::size_t end = text.find(';');
    const std::string_view part = text.substr(0, end);
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    const std::size_t equals = part.find('=');
    if (equals == std::string_view::npos) {
      continue;
    }
    const std::string_view name = part.substr(0, equals);
    const std::string_view value = part.substr(equals + 1);
    for (std::size_t i = 0; i < theme.colors.size(); ++i) {
      if (name == themeColorName(static_cast<ThemeColor>(i))) {
        theme.colors[i] = SettingCodec<glm::vec4>::decode(value).value_or(theme.colors[i]);
      }
    }
    for (const auto& [size, member] : kSizes) {
      if (name == size) {
        theme.*member = SettingCodec<float>::decode(value).value_or(theme.*member);
      }
    }
  }
  return theme;
}

}  // namespace

const Themes& themesOf(const flecs::world& world) {
  static const Themes kDefault{};
  return world.has<Themes>() ? world.get<Themes>() : kDefault;
}

const Theme* findTheme(const flecs::world& world, std::string_view name) {
  const Themes& themes = themesOf(world);
  const auto entry = entryOf(themes, name);
  return entry != themes.list.end() ? &entry->theme : nullptr;
}

std::string currentTheme(const flecs::world& world) {
  const Theme& shown = themeOf(world);
  const Themes& themes = themesOf(world);
  if (const Theme* used = findTheme(world, themes.used); used != nullptr && *used == shown) {
    return themes.used;
  }
  const auto same = std::ranges::find(themes.list, shown, &NamedTheme::theme);
  return same != themes.list.end() ? same->name : std::string{};
}

bool setTheme(const flecs::world& world, std::string_view name, const Theme& theme) {
  if (name.empty()) {
    return false;
  }
  const bool shown = currentTheme(world) == name;
  change<Themes>(world, [&](Themes& themes) {
    if (const auto entry = entryOf(themes, name); entry != themes.list.end()) {
      entry->theme = theme;
    } else {
      themes.list.push_back({.name = std::string{name}, .theme = theme});
    }
    if (shown) {
      themes.used = name;
    }
  });
  if (shown) {
    show(world, theme);
  }
  return true;
}

bool setThemeTemplateGroups(const flecs::world& world, std::string_view name, std::vector<std::string> groups) {
  if (findTheme(world, name) == nullptr) {
    return false;
  }
  change<Themes>(world, [&](Themes& themes) { entryOf(themes, name)->templateGroups = std::move(groups); });
  return true;
}

bool useTheme(const flecs::world& world, std::string_view name) {
  const Theme* found = findTheme(world, name);
  if (found == nullptr) {
    return false;
  }
  const Theme theme = *found;
  change<Themes>(world, [name = std::string{name}](Themes& themes) { themes.used = name; });
  show(world, theme);
  return true;
}

void changeCurrentTheme(const flecs::world& world, const Theme& theme) {
  if (const std::string name = currentTheme(world); !name.empty()) {
    setTheme(world, name, theme);
  } else {
    show(world, theme);
  }
}

bool renameTheme(const flecs::world& world, std::string_view name, std::string_view to) {
  if (to.empty() || findTheme(world, name) == nullptr || findTheme(world, to) != nullptr) {
    return false;
  }
  change<Themes>(world, [from = std::string{name}, to = std::string{to}](Themes& themes) {
    entryOf(themes, from)->name = to;
    if (themes.used == from) {
      themes.used = to;
    }
  });
  return true;
}

bool removeTheme(const flecs::world& world, std::string_view name) {
  const Themes& themes = themesOf(world);
  const auto entry = entryOf(themes, name);
  if (entry == themes.list.end() || themes.list.size() < 2) {
    return false;
  }
  const auto index = static_cast<std::size_t>(entry - themes.list.begin());
  const bool shown = currentTheme(world) == name;
  std::string next;
  change<Themes>(world, [&](Themes& changed) {
    changed.list.erase(changed.list.begin() + static_cast<std::ptrdiff_t>(index));
    next = changed.list[std::min(index, changed.list.size() - 1)].name;
  });
  if (shown) {
    useTheme(world, next);
  }
  return true;
}

void keepThemes(const flecs::world& world, SettingsStore& store, std::string key) {
  std::vector<NamedTheme> own = themesOf(world).list;
  for (const std::string& name : store.get<std::vector<std::string>>(key + "/changed").value_or(std::vector<std::string>{})) {
    if (const std::optional<std::string> text = store.value(std::string{key}.append("/theme/").append(name))) {
      const Theme* known = findTheme(world, name);
      setTheme(world, name, decodeTheme(*text, known != nullptr ? *known : Theme::dark()));
      if (!std::ranges::contains(own, name, &NamedTheme::name)) {  // the application's own name theirs
        const auto groups = store.get<std::vector<std::string>>(std::string{key}.append("/groups/").append(name));
        setThemeTemplateGroups(world, name, groups.value_or(std::vector<std::string>{}));
      }
    }
  }
  if (const std::optional<std::string> used = store.value(key + "/used")) {
    useTheme(world, *used);
  }
  world.observer<const Themes>()
      .event(flecs::OnSet)
      .each([&store, own = std::move(own), key = std::move(key)](const Themes& themes) {
        std::vector<std::string> changed;
        for (const NamedTheme& entry : themes.list) {
          if (!std::ranges::contains(own, entry)) {
            changed.push_back(entry.name);
            store.setValue(key + "/theme/" + entry.name, encodeTheme(entry.theme));
            store.set(key + "/groups/" + entry.name, entry.templateGroups);
          }
        }
        store.set(key + "/changed", changed);
        store.setValue(key + "/used", themes.used);
      });
}

void registerNamedThemes(const flecs::world& world) {
  world.component<Themes>();
  if (!world.has<Themes>()) {
    world.set<Themes>({});
  }
}

}  // namespace plum
