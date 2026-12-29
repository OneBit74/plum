// SPDX-License-Identifier: MPL-2.0
#include "field_overrides.hpp"

#include <cmath>
#include <cstdio>

#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/theme.hpp"
#include "entity_tree_walk.hpp"

namespace plum::dev {
namespace {

std::string number(float value) {
  char text[32];
  std::snprintf(text, sizeof text, "%g", static_cast<double>(std::round(value * 10.0F) / 10.0F));
  return text;
}

const char* radiusName(ThemeRadius radius) {
  switch (radius) {
    case ThemeRadius::Window:
      return "Window";
    case ThemeRadius::Control:
      return "Control";
    case ThemeRadius::Round:
      return "Round";
  }
  return "";
}

FieldOverride themeColor(flecs::entity entity, ThemeColor role, const char* member) {
  return {.text = std::string{themeColorName(role)} + " (Themed." + member + ")",
          .color = themeOf(entity.world())[role],
          .component = entity.world().component<Themed>()};
}

// Where the rectangle layout gave an entity is changed: its rules, else what layout says.
flecs::entity layoutComponent(flecs::entity entity) {
  const flecs::world world = entity.world();
  return entity.has<LayoutItem>() ? flecs::entity{world.component<LayoutItem>()} : flecs::entity{world.component<LayoutRect>()};
}

}  // namespace

std::optional<FieldOverride> overrideOf(flecs::entity entity, flecs::entity component, std::string_view field) {
  if (!detail::alive(entity)) {
    return std::nullopt;
  }
  const flecs::world world = entity.world();
  const Themed* themed = entity.try_get<Themed>();
  const LayoutRect* rect = entity.try_get<LayoutRect>();
  const bool box = component == world.component<BoxVisual>();
  const bool border = component == world.component<BorderVisual>();
  const bool image = component == world.component<ImageVisual>();
  if (themed != nullptr) {
    // With Themed::box the engine makes the state colors from the theme's too.
    if (themed->box && ((box && field == "color") || component == world.component<InteractiveColors>())) {
      return themeColor(entity, *themed->box, "box");
    }
    if (themed->border && border && field == "color") {
      return themeColor(entity, *themed->border, "border");
    }
    if (themed->text && component == world.component<TextVisual>() && field == "color") {
      return themeColor(entity, *themed->text, "text");
    }
    if (themed->image && image && field == "tint") {
      return themeColor(entity, *themed->image, "image");
    }
    if (themed->radius && box && field == "cornerRadii") {
      return FieldOverride{.text = std::string{radiusName(*themed->radius)} + " (Themed.radius)",
                           .component = world.component<Themed>()};
    }
  }
  if (const InteractiveColors* colors = entity.try_get<InteractiveColors>(); colors != nullptr && box && field == "color") {
    return FieldOverride{.text = "InteractiveColors", .color = colors->normal, .component = world.component<InteractiveColors>()};
  }
  if (rect != nullptr) {
    // An image's size stays out: layout starts from it.
    if (field == "size" && (box || border || component == world.component<GradientVisual>())) {
      return FieldOverride{.text = number(rect->size.x) + " \u00d7 " + number(rect->size.y) + " (layout)",
                           .component = layoutComponent(entity)};
    }
    if (field == "pivot" && (box || image)) {
      return FieldOverride{.text = "unused (layout)", .component = layoutComponent(entity)};
    }
  }
  if (component == world.component<Transform2D>() && field == "position") {
    if (const flecs::entity parent = entity.parent(); parent.is_valid() && parent.id() != 0 && parent.has<LayoutContainer>() && isLayoutItem(entity)) {
      return FieldOverride{.text = "placed by its container", .component = layoutComponent(entity)};
    }
  }
  return std::nullopt;
}

}  // namespace plum::dev
