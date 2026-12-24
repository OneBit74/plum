// SPDX-License-Identifier: MPL-2.0
#pragma once

// The Inspector's Theme panel: the application's named themes (plum/ecs/themes.hpp) to
// choose, add, rename and delete, and the shown theme's colors, corner radii and text
// sizes to edit. The application follows in the same frame; every change is an undo step.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

#include "plum/core/undo.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/platform/clipboard.hpp"

namespace plum::dev {

/// A theme as the C++ that adds it: what differs from the closer of dark() and light().
/// `groups`: the template groups it enables (a theme without a name has none).
[[nodiscard]] std::string themeCode(std::string_view name, const Theme& theme, const std::vector<std::string>& groups = {});

class ThemePanel {
 public:
  /// Builds the panel in `page` (in the Inspector's world) for the themes of `app`.
  /// `writes` is counted up for every change (the Inspector lays the application out
  /// again). `clipboard` may be null: then nothing can be copied.
  ThemePanel(flecs::entity page, const flecs::world& app, UndoStack& history, int& writes, IClipboard* clipboard, float textSize);
  ThemePanel(const ThemePanel&) = delete;
  ThemePanel& operator=(const ThemePanel&) = delete;
  ThemePanel(ThemePanel&&) = delete;
  ThemePanel& operator=(ThemePanel&&) = delete;
  ~ThemePanel() = default;

  /// Once per frame, before the Inspector's update: shows the application's themes and
  /// the current one's values.
  void refresh();

  /// The dropdown of the themes.
  [[nodiscard]] flecs::entity list() const { return list_; }
  /// The editor of a value: a ColorPicker for a role ("Accent"; hidden until its swatch is
  /// clicked), a NumberField for a size ("windowRadius"); invalid for other names.
  [[nodiscard]] flecs::entity editor(std::string_view name) const;

 private:
  struct ColorRow {
    ThemeColor role{};
    flecs::entity swatch;
    flecs::entity hex;
    flecs::entity picker;
  };
  struct SizeRow {
    std::string name;
    float Theme::*member{};
    flecs::entity field;
  };

  flecs::entity addRow(flecs::entity parent, const std::string& name) const;
  void addColor(flecs::entity parent, ThemeColor role);
  void addSize(flecs::entity parent, const char* name, float Theme::*member, const char* tip);
  // Runs `change` on the application's themes and records it as a step.
  template <typename F>
  void perform(const std::string& label, F change);
  // Changes one value of the shown theme; `value` is read from and written to a Theme.
  template <typename T, typename Access>
  void edit(const std::string& name, const T& value, Access access);
  void addNew();
  void addCurrentAs(const std::string& name);
  void nameTo(const std::string& name);
  [[nodiscard]] std::string freeName(const std::string& base) const;
  void say(const std::string& text);
  void refreshGroups(const std::string& current);
  void enableGroup(const std::string& group, bool enabled);
  // Of the shown theme.
  [[nodiscard]] std::vector<std::string> groupsOfShown() const;

  flecs::world app_;
  UndoStack& history_;
  int& writes_;
  IClipboard* clipboard_;
  float size_;
  flecs::entity list_;
  flecs::entity name_;
  flecs::entity status_;
  std::vector<ColorRow> colors_;
  std::vector<SizeRow> sizes_;
  flecs::entity groupsTitle_;
  flecs::entity groupList_;            // the application's template groups, a Checkbox each
  std::vector<std::string> groupNames_;  // as listed there
  std::vector<flecs::entity> groupBoxes_;
  // What is shown now.
  std::optional<Theme> shown_;
  std::vector<std::string> shownNames_;
  std::optional<std::string> shownName_;
};

}  // namespace plum::dev
