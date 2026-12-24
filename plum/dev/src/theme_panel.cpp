// SPDX-License-Identifier: MPL-2.0
// The Inspector's Theme panel: see theme_panel.hpp.
#include "theme_panel.hpp"
#include "counted_step.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <memory>
#include <utility>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/widgets.hpp"
#include "panel_parts.hpp"

namespace plum::dev {

namespace {

constexpr float kLabelWidth = 110.0F;

struct SizeField {
  const char* name;
  float Theme::*member;
  const char* tip;
};
constexpr const char* kTextSizeTip = "Widgets take text sizes when they are made: those already there keep theirs";
constexpr std::array<SizeField, 5> kSizeFields{{{"windowRadius", &Theme::windowRadius, "Corners of windows, panels and popups"},
                                                {"controlRadius", &Theme::controlRadius, "Corners of buttons, fields and rows"},
                                                {"textSize", &Theme::textSize, kTextSizeTip},
                                                {"smallTextSize", &Theme::smallTextSize, kTextSizeTip},
                                                {"titleTextSize", &Theme::titleTextSize, kTextSizeTip}}};

// The list of themes and the shown one, before and after a change of the list. The shown
// one is only touched by changes that touched it.
class ThemesChange final : public UndoCommand {
 public:
  struct Snapshot {
    Themes themes;
    Theme shown;
  };
  ThemesChange(const flecs::world& app, Snapshot before, Snapshot after)
      : app_(app), before_(std::move(before)), after_(std::move(after)) {}
  void undo() override { put(before_); }
  void redo() override { put(after_); }

 private:
  void put(const Snapshot& snapshot) {
    app_.set<Themes>(snapshot.themes);
    if (before_.shown != after_.shown) {
      app_.set<Theme>(snapshot.shown);
    }
  }
  flecs::world app_;
  Snapshot before_;
  Snapshot after_;
};

// One value of a theme (`theme`: its name; empty: the application's own, unnamed).
// Consecutive changes of the same value merge.
template <typename T, typename Access>
class ThemeValueChange final : public UndoCommand {
 public:
  ThemeValueChange(const flecs::world& app, std::string theme, std::string value, Access access, T before, T after)
      : app_(app),
        theme_(std::move(theme)),
        value_(std::move(value)),
        access_(access),
        before_(before),
        after_(after) {}
  void undo() override { put(before_); }
  void redo() override { put(after_); }
  bool absorb(UndoCommand& next) override {
    const auto* same = dynamic_cast<ThemeValueChange*>(&next);
    if (same == nullptr || same->theme_ != theme_ || same->value_ != value_) {
      return false;
    }
    after_ = same->after_;
    return true;
  }

 private:
  void put(const T& value) {
    if (theme_.empty()) {
      Theme theme = themeOf(app_);
      access_(theme) = value;
      app_.set<Theme>(theme);
    } else if (const Theme* found = findTheme(app_, theme_)) {
      Theme theme = *found;
      access_(theme) = value;
      setTheme(app_, theme_, theme);
    }
  }
  flecs::world app_;
  std::string theme_;
  std::string value_;
  Access access_;
  T before_;
  T after_;
};

std::string floatCode(float value) {
  std::string text = std::format("{}", value);
  if (text.find_first_of(".en") == std::string::npos) {
    text += ".0";
  }
  return text + "F";
}

std::string quoted(std::string_view text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
    }
    out += c;
  }
  return out + "\"";
}

std::size_t differences(const Theme& a, const Theme& b) {
  std::size_t count = 0;
  for (std::size_t i = 0; i < a.colors.size(); ++i) {
    count += a.colors[i] != b.colors[i] ? 1 : 0;
  }
  return count;
}

}  // namespace

std::string themeCode(std::string_view name, const Theme& theme, const std::vector<std::string>& groups) {
  const bool light = differences(theme, Theme::light()) < differences(theme, Theme::dark());
  const Theme base = light ? Theme::light() : Theme::dark();
  std::string code = std::string{"plum::Theme theme = plum::Theme::"} + (light ? "light" : "dark") + "();\n";
  for (std::size_t i = 0; i < theme.colors.size(); ++i) {
    if (const glm::vec4 c = theme.colors[i]; c != base.colors[i]) {
      code += std::format("theme.set(plum::ThemeColor::{}, {{{}, {}, {}, {}}});\n", themeColorName(static_cast<ThemeColor>(i)),
                          floatCode(c.r), floatCode(c.g), floatCode(c.b), floatCode(c.a));
    }
  }
  for (const SizeField& field : kSizeFields) {
    if (theme.*field.member != base.*field.member) {
      code += std::format("theme.{} = {};\n", field.name, floatCode(theme.*field.member));
    }
  }
  if (name.empty()) {
    return code + "world.set<plum::Theme>(theme);\n";
  }
  code += "plum::setTheme(world, " + quoted(name) + ", theme);\n";
  if (!groups.empty()) {
    std::string list;
    for (const std::string& group : groups) {
      list += (list.empty() ? "" : ", ") + quoted(std::string_view{group});
    }
    code += "plum::setThemeTemplateGroups(world, " + quoted(name) + ", {" + list + "});\n";
  }
  return code;
}

ThemePanel::ThemePanel(flecs::entity page, const flecs::world& app, UndoStack& history, int& writes, IClipboard* clipboard,
                       float textSize)
    : app_(app), history_(history), writes_(writes), clipboard_(clipboard), size_(textSize) {
  list_ = spawn(page, Dropdown{.placeholder = "The application's own", .textSize = size_, .maxVisible = 12},
                Tooltip{.text = "The theme the application shows"});
  list_.observe<SelectionChanged>([this](SelectionChanged& changed) {
    if (changed.index >= 0 && static_cast<std::size_t>(changed.index) < shownNames_.size()) {
      say("");
      const std::string name = shownNames_[static_cast<std::size_t>(changed.index)];
      perform("Use theme " + name, [&] { useTheme(app_, name); });
    }
  });
  const flecs::entity buttons = spawn(
      page, LayoutContainer{.direction = LayoutDirection::Row, .gap = 4, .align = LayoutAlign::Center, .wrap = true});
  const ButtonStyle small{.textSize = size_, .padding = {8.0F, 3.0F, 8.0F, 3.0F}};
  const auto button = [&](const char* label, const char* tip, auto run) {
    compose(makeButton(buttons, label, small), Tooltip{.text = tip}).template observe<Click>([this, run](Click&) {
      say("");
      run();
    });
  };
  button("New", "A new theme that starts as a copy of the shown one", [this] { addNew(); });
  button("Delete", "Deletes the shown theme and shows the next one", [this] {
    const std::string name = currentTheme(app_);
    if (name.empty()) {
      say("The application set this theme itself: it is not in the list");
    } else if (themesOf(app_).list.size() < 2) {
      say("The last theme stays");
    } else {
      perform("Delete theme " + name, [&] { removeTheme(app_, name); });
    }
  });
  button("Copy C++", "Copies the shown theme as code for the application", [this] {
    if (clipboard_ == nullptr) {
      say("The application gave the Inspector no clipboard (DevToolsConfig::clipboard)");
      return;
    }
    clipboard_->setClipboardText(themeCode(currentTheme(app_), themeOf(app_), groupsOfShown()));
    say("Copied");
  });
  name_ = spawn(page, TextField{.textSize = size_, .placeholder = "Name"},
                Tooltip{.text = "The shown theme's name; Enter renames it, or adds the application's own theme to the "
                                "list. Code that uses the old name has to be changed too."});
  const auto apply = [this] { nameTo(name_.get<TextField>().text); };
  name_.observe<TextSubmitted>(apply);
  name_.observe<FocusLost>(apply);
  status_ = makeLabel(page, "", size_, ThemeColor::TextDim);
  status_.ensure<TextVisual>().wrap = true;
  status_.add<Hidden>();

  const flecs::entity scroll =
      spawn(page, LayoutContainer{.direction = LayoutDirection::Column, .gap = 4, .align = LayoutAlign::Stretch},
            LayoutItem{SizeRule::grow(), SizeRule::grow()}, ScrollContainer{});
  groupsTitle_ = compose(makeLabel(scroll, "Template groups it enables", size_, ThemeColor::TextDim),
                         Tooltip{.text = "Their versions of templates are shown while the theme is used. Groups are made "
                                         "and filled in the Templates tab"});
  groupList_ = spawn(scroll, LayoutContainer{.direction = LayoutDirection::Column, .gap = 4});
  for (std::size_t i = 0; i < static_cast<std::size_t>(ThemeColor::Count); ++i) {
    addColor(scroll, static_cast<ThemeColor>(i));
  }
  for (const SizeField& field : kSizeFields) {
    addSize(scroll, field.name, field.member, field.tip);
  }
}

flecs::entity ThemePanel::addRow(flecs::entity parent, const std::string& name) const {
  const flecs::entity row =
      spawn(parent, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center});
  makeLabel(row, name, size_, ThemeColor::TextDim).set<LayoutItem>({SizeRule::fixed(kLabelWidth), SizeRule::fit()});
  return row;
}

void ThemePanel::addColor(flecs::entity parent, ThemeColor role) {
  const std::string name{themeColorName(role)};
  const flecs::entity row = addRow(parent, name);
  const flecs::entity swatch =
      compose(makeSwatch(row), Interactive{}, Focusable{}, Tooltip{.text = "Pick a color"},
              Accessible{.role = AccessRole::Button, .name = name + " color"});
  const flecs::entity hex = makeLabel(row, "", size_, ThemeColor::Text);
  hex.ensure<TextVisual>().features = "tnum";
  const flecs::entity picker = spawn(parent, ColorPicker{.size = 150}, Hidden{});
  swatch.observe<Click>([picker](Click&) { setShown(picker, picker.has<Hidden>()); });
  picker.observe<ColorChanged>([this, name = std::string{name}, role](ColorChanged& changed) {
    edit(name, changed.color,
         [role](Theme& theme) -> glm::vec4& { return theme.colors[static_cast<std::size_t>(role)]; });
  });
  colors_.push_back({role, swatch, hex, picker});
}

void ThemePanel::addSize(flecs::entity parent, const char* name, float Theme::*member, const char* tip) {
  const flecs::entity field = spawn(addRow(parent, name),
                                    NumberField{.min = 0, .max = 200, .decimals = 1, .scrub = true, .width = 60, .textSize = size_},
                                    Tooltip{.text = tip});
  field.observe<ValueChanged>([this, name = std::string{name}, member](ValueChanged& changed) {
    edit(name, static_cast<float>(changed.value), [member](Theme& theme) -> float& { return theme.*member; });
  });
  sizes_.push_back({name, member, field});
}

template <typename F>
void ThemePanel::perform(const std::string& label, F change) {
  ThemesChange::Snapshot before{themesOf(app_), themeOf(app_)};
  change();
  ThemesChange::Snapshot after{themesOf(app_), themeOf(app_)};
  if (before.themes == after.themes && before.shown == after.shown) {
    return;
  }
  ++writes_;
  history_.push(label, counted<ThemesChange>(writes_, app_, std::move(before), std::move(after)));
}

template <typename T, typename Access>
void ThemePanel::edit(const std::string& name, const T& value, Access access) {
  Theme theme = themeOf(app_);
  const T before = access(theme);
  if (before == value) {
    return;
  }
  const std::string shown = currentTheme(app_);
  access(theme) = value;
  changeCurrentTheme(app_, theme);
  ++writes_;
  history_.push("Change " + (shown.empty() ? std::string{"theme"} : shown) + "." + name,
                counted<ThemeValueChange<T, Access>>(writes_, app_, shown, name, access, before, value), true);
}

std::string ThemePanel::freeName(const std::string& base) const {
  std::string name = base;
  for (int number = 2; findTheme(app_, name) != nullptr; ++number) {
    name = base + " " + std::to_string(number);
  }
  return name;
}

// What is shown as a theme of its own, template groups included.
void ThemePanel::addCurrentAs(const std::string& name) {
  const Themes& themes = themesOf(app_);
  const auto used = std::ranges::find(themes.list, themes.used, &NamedTheme::name);
  std::vector<std::string> groups = used != themes.list.end() ? used->templateGroups : std::vector<std::string>{};
  setTheme(app_, name, themeOf(app_));
  setThemeTemplateGroups(app_, name, std::move(groups));
  useTheme(app_, name);
}

std::vector<std::string> ThemePanel::groupsOfShown() const {
  const std::string current = currentTheme(app_);
  const Themes& themes = themesOf(app_);
  const auto entry = std::ranges::find(themes.list, current, &NamedTheme::name);
  return !current.empty() && entry != themes.list.end() ? entry->templateGroups : std::vector<std::string>{};
}

void ThemePanel::enableGroup(const std::string& group, bool enabled) {
  const std::string current = currentTheme(app_);
  std::vector<std::string> groups = groupsOfShown();
  if (current.empty()) {
    say("The application set this theme itself: give it a name first");
  } else if (std::ranges::contains(groups, group) != enabled) {
    if (enabled) {
      groups.push_back(group);
    } else {
      std::erase(groups, group);
    }
    perform((enabled ? "Enable group " : "Disable group ") + group + " in " + current,
            [&] { setThemeTemplateGroups(app_, current, std::move(groups)); });
  }
}

// The application's groups, and those the theme names that there are not: to be taken out.
void ThemePanel::refreshGroups(const std::string& current) {
  const std::vector<std::string> used = groupsOfShown();
  std::vector<std::string> names;
  for (const flecs::entity group : templateGroupsOf(app_)) {
    names.emplace_back(group.name().c_str());
  }
  const std::size_t known = names.size();
  std::ranges::copy_if(used, std::back_inserter(names), [&](const std::string& n) { return !std::ranges::contains(names, n); });
  if (names != groupNames_) {
    for (const flecs::entity box : groupBoxes_) {
      box.destruct();
    }
    groupBoxes_.clear();
    groupNames_ = names;
    for (const std::string& name : names) {
      const flecs::entity box = spawn(groupList_, Checkbox{.textSize = size_});
      box.observe<Toggled>([this, name = name](Toggled& toggled) { enableGroup(name, toggled.on); });
      groupBoxes_.push_back(box);
    }
  }
  for (std::size_t i = 0; i < names.size(); ++i) {
    const std::string label = names[i] + (i < known ? "" : " (there is none)");
    // Without a name the theme shows what the one used before enabled, and nothing can be chosen.
    const bool on = !current.empty() && std::ranges::contains(used, names[i]);
    if (const Checkbox& box = groupBoxes_[i].get<Checkbox>(); box.checked != on || box.label != label) {
      Checkbox& changed = groupBoxes_[i].ensure<Checkbox>();
      changed.checked = on;
      changed.label = label;
      groupBoxes_[i].modified<Checkbox>();
    }
  }
  setShown(groupsTitle_, !names.empty());
  setShown(groupList_, !names.empty());
}

void ThemePanel::addNew() {
  const std::string name = freeName("New theme");
  perform("Add theme " + name, [&] {
    addCurrentAs(name);
  });
}

void ThemePanel::nameTo(const std::string& name) {
  // Only what was typed for the theme that is still shown.
  const std::string current = currentTheme(app_);
  if (!shownName_ || current != *shownName_ || name == current) {
    return;
  }
  if (name.empty() || findTheme(app_, name) != nullptr) {
    say(name.empty() ? "A theme needs a name" : "There is a theme called " + name + " already");
    shownName_.reset();  // shows the name it has
    return;
  }
  if (current.empty()) {
    perform("Add theme " + name, [&] {
      addCurrentAs(name);
    });
  } else {
    perform("Rename theme " + current, [&] { renameTheme(app_, current, name); });
  }
}

void ThemePanel::say(const std::string& text) {
  setText(status_, text);
  setShown(status_, !text.empty());
}

void ThemePanel::refresh() {
  if (!isShown(list_)) {
    return;
  }
  const std::string current = currentTheme(app_);
  std::vector<std::string> names;
  for (const NamedTheme& entry : themesOf(app_).list) {
    names.push_back(entry.name);
  }
  const auto at = std::ranges::find(names, current);
  const int selected = at != names.end() ? static_cast<int>(at - names.begin()) : -1;
  if (names != shownNames_ || list_.get<Dropdown>().selected != selected) {
    shownNames_ = std::move(names);
    Dropdown& dropdown = list_.ensure<Dropdown>();
    dropdown.options = shownNames_;
    dropdown.selected = selected;
    list_.modified<Dropdown>();
  }
  if (shownName_ != current) {
    shownName_ = current;
    name_.ensure<TextField>().text = current;
    name_.modified<TextField>();
  }
  refreshGroups(current);
  const Theme& theme = themeOf(app_);
  if (shown_ == theme) {
    return;
  }
  shown_ = theme;
  for (const ColorRow& row : colors_) {
    const glm::vec4 color = theme[row.role];
    setSwatchColor(row.swatch, color);
    setText(row.hex, colorToHex(color, color.a < 1.0F));
    if (row.picker.get<ColorPicker>().color != color) {
      row.picker.ensure<ColorPicker>().color = color;
      row.picker.modified<ColorPicker>();
    }
  }
  for (const SizeRow& row : sizes_) {
    if (row.field.get<NumberField>().value != theme.*row.member) {
      row.field.ensure<NumberField>().value = theme.*row.member;
      row.field.modified<NumberField>();
    }
  }
}

flecs::entity ThemePanel::editor(std::string_view name) const {
  for (const ColorRow& row : colors_) {
    if (themeColorName(row.role) == name) {
      return row.picker;
    }
  }
  const auto size = std::ranges::find(sizes_, name, &SizeRow::name);
  return size != sizes_.end() ? size->field : flecs::entity{};
}

}  // namespace plum::dev
