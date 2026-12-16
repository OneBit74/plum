#pragma once

// Internal to the widgets (engine/ecs/src/widgets/): what the widget files share, and the
// set-up / update / placement steps that updateWidgets() (widgets.cpp) runs for each type.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"
#include "engine/render/renderer.hpp"

namespace engine::detail {

// Set-up markers, so each widget (or reorderable item) is configured once.
struct ReorderItem {};
struct HandleReady {};
struct SliderReady {};
struct DropdownReady {};
struct ColorPickerReady {};
struct CheckboxReady {};
struct ToggleReady {};
struct RadioReady {};

inline constexpr std::string_view kCheck = "\xE2\x9C\x93";  // U+2713 check mark

bool alive(flecs::entity e);

// A part's box: an explicit color, or a theme role (resolved when drawing, so theme
// changes show at once). `interactive`: state colors (hover, press...) from it.
void styleBox(flecs::entity e, const std::optional<glm::vec4>& color, ThemeColor role, bool interactive);
// A part's corners: the theme's radius for `role` (resolved when drawing), unless the
// part already has a radius role or its own BoxVisual::cornerRadii.
void styleCorners(flecs::entity e, ThemeRadius role);
// A part's text color: explicit, or a theme role.
void styleText(flecs::entity e, const std::optional<glm::vec4>& color, ThemeColor role);

// The per-frame pattern every widget type follows: collect the entities with `Widget`
// first (set-up adds components and observers, which must not happen while a query is
// iterated), set up those without the `Ready` marker (set-up adds it), then update each one
// so changes made from code show.
template <typename Widget, typename Ready, typename SetUp, typename Update>
void forEachWidget(flecs::world& world, SetUp&& setUp, Update&& update) {
  std::vector<flecs::entity> entities;
  world.each([&](flecs::entity e, const Widget&) { entities.push_back(e); });
  for (const flecs::entity e : entities) {
    if (!e.has<Ready>()) {
      setUp(e);
    }
    update(e);
  }
}

// --- Per widget type (one file each) ---

// reorder_resize.cpp
void setUpReorderItem(flecs::entity container, flecs::entity item, const std::string& kind);
void setUpHandle(flecs::entity handle);
void placeHandle(flecs::entity handle, const ResizeHandle& resize);

// slider.cpp
void setUpSlider(flecs::entity slider);
void placeKnob(flecs::entity slider, const Slider& s);

// dropdown.cpp
void setUpDropdown(flecs::entity dropdown);
void updateDropdown(flecs::entity dropdown, const IRenderer& renderer);

// color_picker.cpp
void setUpColorPicker(flecs::entity picker);
void updateColorPicker(flecs::entity picker);

// choices.cpp
void setUpCheckbox(flecs::entity e);
void updateCheckbox(flecs::entity e);
void setUpToggle(flecs::entity e);
void updateToggle(flecs::entity e);
void setUpRadioGroup(flecs::entity group);
void updateRadioGroup(flecs::entity group);

}  // namespace engine::detail
