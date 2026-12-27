// SPDX-License-Identifier: MPL-2.0
// Popups (dropdown lists, context menus, tooltips) and menu rows.
#include "widget_parts.hpp"

#include <algorithm>
#include <cmath>

#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scene.hpp"

namespace plum::detail {

namespace {

constexpr float kRowPadding = 4.0F;  // above and below a menu row

}  // namespace

flecs::entity topOf(flecs::entity e) {
  while (e.parent().id() != 0) {
    e = e.parent();
  }
  return e;
}

flecs::entity makePopup(flecs::entity owner, const std::optional<glm::vec4>& color) {
  const flecs::entity popup =
      owner.world().entity()
          .child_of(topOf(owner))
          .add<WidgetPart>()
          .set<Transform2D>({})
          .set<DrawOrder>({.layer = effectiveDrawOrder(owner).layer})
          .set<LayoutContainer>({.direction = LayoutDirection::Column, .padding = {2, 2, 2, 2},
                                 .align = LayoutAlign::Stretch})
          .set<LayoutItem>({})
          .set<BoxVisual>({})
          .set<BorderVisual>({.width = 1.0F})
          .set<Themed>({.border = ThemeColor::Border})
          .set<ShadowVisual>({.offset = {0.0F, 3.0F}, .blur = 12.0F})
          .add<Floating>()  // the top entity may be a container
          .add<KeepsFocus>()
          // Opens in front of every other window; it never raises itself (on a press or when
          // it takes focus), so a submenu stays in front of the menu that opened it.
          .set<StackingContext>({.raiseOnPress = false});
  styleBox(popup, color, ThemeColor::Surface, false);
  styleCorners(popup, ThemeRadius::Window);
  return popup;
}

void placePopup(flecs::entity popup, glm::vec2 below, glm::vec2 above, const IRenderer& renderer) {
  const LayoutRect* rect = popup.try_get<LayoutRect>();
  const glm::vec2 size = rect != nullptr ? rect->size : glm::vec2{0.0F};
  const glm::vec2 own = viewportOf(popup);  // the popup's window (several native windows)
  const glm::vec2 viewport = own.x > 0.0F ? own : renderer.viewportSize();
  // Above when it would leave the window below and fits above (as native menus do).
  const bool flip = viewport.y > 0.0F && below.y + size.y > viewport.y && above.y - size.y >= 0.0F;
  glm::vec2 topLeft = flip ? glm::vec2{above.x, above.y - size.y} : below;
  // Further left when it would leave the window at the right.
  if (viewport.x > 0.0F && topLeft.x + size.x > viewport.x) {
    topLeft.x = std::max(viewport.x - size.x, std::min(topLeft.x, 0.0F));
  }
  const WorldTransform2D* topWorld = popup.parent().try_get<WorldTransform2D>();
  const glm::mat3 toTop = topWorld != nullptr && invertible(topWorld->matrix)
                              ? glm::inverse(topWorld->matrix)
                              : glm::mat3{1.0F};
  popup.ensure<Transform2D>().position = glm::vec2{toTop * glm::vec3{topLeft, 1.0F}};
}

flecs::entity makeMenuRow(flecs::entity popup, const std::string& text, bool checked, const MenuRowStyle& style) {
  const flecs::world world = popup.world();
  const flecs::entity row = world.entity()
                                .child_of(popup)
                                .add<WidgetPart>()
                                .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                       .padding = {8, kRowPadding, 8, kRowPadding}, .gap = 6,
                                                       .align = LayoutAlign::Center})
                                .set<BoxVisual>({})
                                .add<Interactive>();
  // A check mark column (filled when checked), then the text.
  const flecs::entity mark = world.entity().child_of(row)
      .add<WidgetPart>()
      .set<LayoutItem>({SizeRule::fixed(style.size), SizeRule::fit()})
      .set<TextVisual>({.text = checked ? std::string{kCheck} : std::string{}, .size = style.size});
  styleText(mark, style.textColor, ThemeColor::Text);
  const flecs::entity label = world.entity().child_of(row)
      .add<WidgetPart>()
      .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
      .set<TextVisual>({.text = text, .size = style.size});
  styleText(label, style.textColor, ThemeColor::Text);
  return row;
}

void styleMenuRow(flecs::entity row, bool highlighted, bool enabled, const MenuRowStyle& style) {
  const bool lit = highlighted && enabled;
  styleBox(row, lit ? style.highlightColor : style.rowColor, lit ? ThemeColor::Accent : ThemeColor::Surface,
           enabled);
  styleCorners(row, ThemeRadius::Control);
  if (enabled != row.has<Interactive>()) {
    enabled ? row.add<Interactive>() : row.remove<Interactive>();
  }
  const ThemeColor text = !enabled ? ThemeColor::TextDim : lit ? ThemeColor::TextOnAccent : ThemeColor::Text;
  row.children([&](flecs::entity part) {
    if (part.has<TextVisual>()) {
      styleText(part, enabled ? style.textColor : std::nullopt, text);
    }
  });
}

flecs::entity makeMenuHeader(flecs::entity popup, const std::string& text, const MenuRowStyle& style) {
  const flecs::entity header = popup.world().entity()
      .child_of(popup)
      .add<WidgetPart>()
      .set<LayoutContainer>({.padding = {8, 6, 8, 2}})
      .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
  const flecs::entity label = popup.world().entity().child_of(header)
      .add<WidgetPart>()
      .set<TextVisual>({.text = text, .size = std::round(style.size * 0.8F)});
  styleText(label, std::nullopt, ThemeColor::TextDim);
  return header;
}

void setMenuRowChecked(flecs::entity row, bool checked) {
  flecs::entity mark;
  row.children([&](flecs::entity part) {
    if (!mark.is_valid() && part.has<TextVisual>()) {
      mark = part;
    }
  });
  setLabel(mark, checked ? std::string{kCheck} : std::string{});
}

}  // namespace plum::detail
