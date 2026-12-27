// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/theme.hpp"

#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/themes.hpp"

#include "clipping.hpp"

namespace plum {

std::string_view themeColorName(ThemeColor role) {
  constexpr std::array<std::string_view, static_cast<std::size_t>(ThemeColor::Count)> kNames{
      "Window",       "Surface", "Raised",    "Field", "Border",    "Text",   "TextDim",
      "TextOnAccent", "Accent",  "Selection", "Focus", "Scrollbar", "Danger", "Shadow"};
  static_assert(!kNames.back().empty(), "a name for every role");
  return role < ThemeColor::Count ? kNames[static_cast<std::size_t>(role)] : std::string_view{};
}

Theme Theme::dark() {
  Theme t;
  t.set(ThemeColor::Window, {0.11F, 0.12F, 0.16F, 0.97F});
  t.set(ThemeColor::Surface, {0.15F, 0.16F, 0.21F, 1.0F});
  t.set(ThemeColor::Raised, {0.22F, 0.24F, 0.31F, 1.0F});
  t.set(ThemeColor::Field, {0.07F, 0.08F, 0.10F, 1.0F});
  t.set(ThemeColor::Border, {0.45F, 0.47F, 0.55F, 0.8F});
  t.set(ThemeColor::Text, {0.92F, 0.92F, 0.95F, 1.0F});
  t.set(ThemeColor::TextDim, {0.62F, 0.64F, 0.72F, 1.0F});
  t.set(ThemeColor::TextOnAccent, {1.0F, 1.0F, 1.0F, 1.0F});
  t.set(ThemeColor::Accent, {0.36F, 0.42F, 0.95F, 1.0F});
  t.set(ThemeColor::Selection, {0.30F, 0.45F, 0.90F, 0.55F});
  t.set(ThemeColor::Focus, {0.55F, 0.75F, 1.0F, 1.0F});
  t.set(ThemeColor::Scrollbar, {1.0F, 1.0F, 1.0F, 0.35F});
  t.set(ThemeColor::Danger, {0.80F, 0.30F, 0.35F, 1.0F});
  t.set(ThemeColor::Shadow, {0.0F, 0.0F, 0.0F, 0.45F});
  return t;
}

Theme Theme::light() {
  Theme t;
  t.set(ThemeColor::Window, {0.96F, 0.96F, 0.97F, 0.98F});
  t.set(ThemeColor::Surface, {0.91F, 0.92F, 0.94F, 1.0F});
  t.set(ThemeColor::Raised, {0.84F, 0.85F, 0.89F, 1.0F});
  t.set(ThemeColor::Field, {1.0F, 1.0F, 1.0F, 1.0F});
  t.set(ThemeColor::Border, {0.55F, 0.57F, 0.63F, 0.9F});
  t.set(ThemeColor::Text, {0.10F, 0.11F, 0.14F, 1.0F});
  t.set(ThemeColor::TextDim, {0.40F, 0.42F, 0.48F, 1.0F});
  t.set(ThemeColor::TextOnAccent, {1.0F, 1.0F, 1.0F, 1.0F});
  t.set(ThemeColor::Accent, {0.20F, 0.38F, 0.90F, 1.0F});
  t.set(ThemeColor::Selection, {0.30F, 0.50F, 0.95F, 0.35F});
  t.set(ThemeColor::Focus, {0.20F, 0.45F, 0.95F, 1.0F});
  t.set(ThemeColor::Scrollbar, {0.0F, 0.0F, 0.0F, 0.30F});
  t.set(ThemeColor::Danger, {0.85F, 0.25F, 0.30F, 1.0F});
  t.set(ThemeColor::Shadow, {0.0F, 0.0F, 0.0F, 0.18F});
  return t;
}

const Theme& themeOf(const flecs::world& world) {
  static const Theme kDark = Theme::dark();
  return world.has<Theme>() ? world.get<Theme>() : kDark;
}

CornerRadii cornerRadiiOf(flecs::entity entity) {
  return detail::cornerRadiiOf(entity, entity.try_get<BoxVisual>(), entity.try_get<ImageVisual>());
}

CornerRadii detail::cornerRadiiOf(flecs::entity entity, const BoxVisual* box, const ImageVisual* image) {
  if (box == nullptr && image != nullptr && image->cornerRadii != CornerRadii{0.0F}) {
    return image->cornerRadii;
  }
  if (const Themed* themed = entity.try_get<Themed>(); themed != nullptr && themed->radius) {
    return CornerRadii{themeOf(entity.world()).radius(*themed->radius)};
  }
  return box != nullptr ? box->cornerRadii : CornerRadii{0.0F};
}

void registerThemeComponents(const flecs::world& world) {
  world.component<Theme>();
  world.component<Themed>();
  registerNamedThemes(world);
}

}  // namespace plum
