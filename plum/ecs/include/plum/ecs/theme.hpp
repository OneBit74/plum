// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/render/box.hpp"

namespace plum {

/// The roles a theme assigns colors to.
enum class ThemeColor : std::uint8_t {
  Window,        // window and panel backgrounds
  Surface,       // areas inside windows: list rows, popups
  Raised,        // controls: buttons, dropdowns
  Field,         // input areas: text fields, slider tracks
  Border,        // outlines, separators, grips
  Text,          // body text
  TextDim,       // secondary text, placeholders
  TextOnAccent,  // text on accent-colored backgrounds
  Accent,        // primary actions, highlights, slider knobs
  Selection,     // selected text
  Focus,         // the focus ring
  Scrollbar,     // scrollbar thumbs
  Danger,        // destructive actions, errors
  Shadow,        // shadows under windows and popups (ShadowVisual)
  Count,
};

/// A role's name as in the code ("TextDim").
[[nodiscard]] std::string_view themeColorName(ThemeColor role);

/// The corner radius roles of a theme (see Themed::radius).
enum class ThemeRadius : std::uint8_t {
  Window,   // windows, panels, popups: Theme::windowRadius
  Control,  // buttons, fields, dropdowns, list rows: Theme::controlRadius
  Round,    // fully round: pills and circles (slider tracks and knobs, markers)
};

/// Colors (straight alpha), corner radii and text sizes shared by the engine's widgets and anything that
/// uses Themed. A world singleton: `world.set<Theme>(Theme::light())`; without one the
/// dark theme applies. Changes take effect in the next frame everywhere (colors are
/// resolved when drawing), except text sizes: widgets take them when they are made. Named
/// themes to choose from: themes.hpp.
struct Theme {
  std::array<glm::vec4, static_cast<std::size_t>(ThemeColor::Count)> colors{};
  float textSize{15.0F};
  float smallTextSize{13.0F};
  float titleTextSize{19.0F};
  float windowRadius{10.0F};   // pixels; 0 for square windows
  float controlRadius{5.0F};   // pixels; 0 for square controls

  [[nodiscard]] glm::vec4 operator[](ThemeColor role) const { return colors[static_cast<std::size_t>(role)]; }
  void set(ThemeColor role, glm::vec4 color) { colors[static_cast<std::size_t>(role)] = color; }
  /// The radius of a role (Round: large enough to round any box fully).
  [[nodiscard]] float radius(ThemeRadius role) const {
    switch (role) {
      case ThemeRadius::Window: return windowRadius;
      case ThemeRadius::Control: return controlRadius;
      case ThemeRadius::Round: return 1e6F;
    }
    return 0.0F;
  }

  bool operator==(const Theme&) const = default;

  [[nodiscard]] static Theme dark();
  [[nodiscard]] static Theme light();
};

/// The world's theme (the dark theme when none is set).
[[nodiscard]] const Theme& themeOf(const flecs::world& world);

/// Takes an entity's colors from theme roles instead of its visuals' own: `box` for its
/// BoxVisual, `text` for its TextVisual, `border` for its BorderVisual, `image` for its ImageVisual. With `interactive`,
/// the box color follows the entity's state (or StateFrom's source) like
/// InteractiveColors::fromBase(box color).
/// `radius` takes the corner radius of all four corners from the theme instead of
/// BoxVisual::cornerRadii (and so for the border and gradient, unless they have their own).
struct Themed {
  std::optional<ThemeColor> box{};
  std::optional<ThemeColor> text{};
  std::optional<ThemeColor> border{};
  bool interactive{false};
  std::optional<ThemeRadius> radius{};
  std::optional<ThemeColor> image{};  // the ImageVisual's tint: for white icons
};

/// The corner radii an entity's box uses, and its border and gradient unless they have
/// their own: Themed::radius from the world's theme, else BoxVisual::cornerRadii, else none. An
/// entity without a box that shows a rounded image has the image's (ImageVisual::cornerRadii).
/// Drawing, picking and the focus ring all go through this.
[[nodiscard]] CornerRadii cornerRadiiOf(flecs::entity entity);

}  // namespace plum
