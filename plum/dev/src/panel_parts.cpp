#include "panel_parts.hpp"

#include <algorithm>
#include <cmath>

#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"

namespace plum::dev {
namespace {

constexpr float kCell = 8.0F;  // the backdrop's squares
constexpr glm::vec2 kSwatch{36.0F, 18.0F};
constexpr glm::vec2 kSwatchInside = kSwatch - 2.0F;  // within its border
constexpr glm::vec4 kLightSquare{0.80F, 0.80F, 0.80F, 1.0F};
constexpr glm::vec4 kDarkSquare{0.50F, 0.50F, 0.50F, 1.0F};

// Every other square of 6 x 3 over a swatch.
Path swatchSquares() {
  constexpr glm::vec2 cell{kSwatchInside.x / 6.0F, kSwatchInside.y / 3.0F};
  Path squares;
  for (int row = 0; row < 3; ++row) {
    for (int column = row % 2; column < 6; column += 2) {
      const glm::vec2 lo = cell * glm::vec2{static_cast<float>(column), static_cast<float>(row)};
      const glm::vec2 hi = lo + cell;
      squares.moveTo(lo).lineTo({hi.x, lo.y}).lineTo(hi).lineTo({lo.x, hi.y}).close();
    }
  }
  return squares;
}

// The first descendant of `e` with the tag T.
template <typename T>
flecs::entity partOf(flecs::entity e) {
  flecs::entity found;
  e.children([&](flecs::entity child) {
    if (!found.is_valid()) {
      found = child.has<T>() ? child : partOf<T>(child);
    }
  });
  return found;
}

}  // namespace

void setText(flecs::entity label, const std::string& text) {
  if (label.get<TextVisual>().text != text) {
    label.ensure<TextVisual>().text = text;
    label.modified<TextVisual>();
  }
}

void setShown(flecs::entity e, bool shown) {
  if (shown == e.has<Hidden>()) {
    if (shown) {
      e.remove<Hidden>();
    } else {
      e.add<Hidden>();
    }
  }
}

bool isShown(flecs::entity e) {
  if (!e.is_valid() || !e.is_alive()) {
    return false;
  }
  for (flecs::entity at = e; at.is_valid() && at.id() != 0; at = at.parent()) {
    if (at.has<Hidden>()) {
      return false;
    }
  }
  return true;
}

void drawCheckers(IRenderer& renderer, const Theme& theme, const ClipRect& area, const ClipRect& clip,
                  const EffectiveDrawOrder& order) {
  const ClipRect shown{glm::max(area.min, clip.min), glm::min(area.max, clip.max)};
  if (shown.empty()) {
    return;
  }
  const glm::vec4 light = theme[ThemeColor::Surface];
  const glm::vec4 dark = glm::vec4{glm::mix(glm::vec3{light}, glm::vec3{theme[ThemeColor::Text]}, 0.12F), 1.0F};
  renderer.drawBox({.center = (shown.min + shown.max) * 0.5F, .size = shown.max - shown.min,
                    .color = glm::vec4{glm::vec3{light}, 1.0F}, .layer = order.layer, .z = order.z,
                    .stack = order.stack, .clip = clip});
  const auto columns = static_cast<int>(std::ceil((shown.max.x - shown.min.x) / kCell));
  const auto rows = static_cast<int>(std::ceil((shown.max.y - shown.min.y) / kCell));
  for (int row = 0; row < rows; ++row) {
    for (int column = row % 2; column < columns; column += 2) {
      const glm::vec2 lo = shown.min + (glm::vec2{static_cast<float>(column), static_cast<float>(row)} * kCell);
      const glm::vec2 hi = glm::min(lo + kCell, shown.max);
      renderer.drawBox({.center = (lo + hi) * 0.5F, .size = hi - lo, .color = dark, .layer = order.layer,
                        .z = order.z, .stack = order.stack, .clip = clip});
    }
  }
}

bool containsText(std::string_view text, std::string_view part) {
  const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
  return !std::ranges::search(text, part, {}, lower, lower).empty();
}

flecs::entity treeRowAt(flecs::entity tree, glm::vec2 at) {
  flecs::entity found;
  tree.children([&](flecs::entity row) {
    const WorldTransform2D* world = row.try_get<WorldTransform2D>();
    const LayoutRect* rect = row.try_get<LayoutRect>();
    if (found.is_valid() || !row.has<TreeRow>() || world == nullptr || rect == nullptr ||
        std::abs(glm::determinant(world->matrix)) < 1e-12F) {
      return;
    }
    const glm::vec2 local = transformPoint(glm::inverse(world->matrix), at);
    if (local.x >= 0.0F && local.y >= 0.0F && local.x <= rect->size.x && local.y <= rect->size.y) {
      found = row;
    }
  });
  return found;
}

flecs::entity makeSwatch(flecs::entity parent) {
  const flecs::entity swatch =
      spawn(parent, BoxVisual{}, BorderVisual{.width = 1.0F}, Themed{.border = ThemeColor::Border, .radius = ThemeRadius::Control},
            LayoutContainer{.padding = {1.0F, 1.0F, 1.0F, 1.0F}, .align = LayoutAlign::Stretch},
            LayoutItem{SizeRule::fixed(kSwatch.x), SizeRule::fixed(kSwatch.y)});
  // Not the swatch itself clips: that would cut off its focus ring.
  const flecs::entity inside =
      spawn(swatch, BoxVisual{.color = kLightSquare}, Themed{.radius = ThemeRadius::Control}, ClipsChildren{},
            LayoutContainer{.align = LayoutAlign::Stretch}, LayoutItem{SizeRule::grow(), SizeRule::grow()});
  spawn(inside, SwatchSquares{}, floatingAt({0.0F, 0.0F}), PathVisual{.path = swatchSquares(), .fill = kDarkSquare}, Hidden{});
  // At the same z boxes are drawn before paths: the color would lie under the squares.
  spawn(inside, SwatchColor{}, BoxVisual{}, LayoutItem{SizeRule::grow(), SizeRule::grow()}, DrawOrder{.z = 1.0F});
  return swatch;
}

void setSwatchColor(flecs::entity swatch, const glm::vec4& color) {
  const flecs::entity shown = partOf<SwatchColor>(swatch);
  if (shown.get<BoxVisual>().color != color) {
    shown.ensure<BoxVisual>().color = color;
    shown.modified<BoxVisual>();
  }
  setShown(partOf<SwatchSquares>(swatch), color.a < 1.0F);
}

}  // namespace plum::dev
