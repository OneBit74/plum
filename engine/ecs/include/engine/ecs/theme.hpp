#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <flecs.h>
#include <glm/glm.hpp>

namespace engine {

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
  Count,
};

/// Colors (straight alpha) and text sizes shared by the engine's widgets and anything that
/// uses Themed. A world singleton: `world.set<Theme>(Theme::light())`; without one the
/// dark theme applies. Changes take effect in the next frame everywhere (colors are
/// resolved when drawing).
struct Theme {
  std::array<glm::vec4, static_cast<std::size_t>(ThemeColor::Count)> colors{};
  float textSize{15.0F};
  float smallTextSize{13.0F};
  float titleTextSize{19.0F};

  [[nodiscard]] glm::vec4 operator[](ThemeColor role) const { return colors[static_cast<std::size_t>(role)]; }
  void set(ThemeColor role, glm::vec4 color) { colors[static_cast<std::size_t>(role)] = color; }

  [[nodiscard]] static Theme dark();
  [[nodiscard]] static Theme light();
};

/// The world's theme (the dark theme when none is set).
[[nodiscard]] const Theme& themeOf(const flecs::world& world);

/// Takes an entity's colors from theme roles instead of its visuals' own: `box` for its
/// BoxVisual, `text` for its TextVisual, `border` for its BorderVisual. With `interactive`,
/// the box color follows the entity's state like InteractiveColors::fromBase(box color).
struct Themed {
  std::optional<ThemeColor> box{};
  std::optional<ThemeColor> text{};
  std::optional<ThemeColor> border{};
  bool interactive{false};
};

void registerThemeComponents(flecs::world& world);

}  // namespace engine
