// SPDX-License-Identifier: MPL-2.0
#include "panel_parts.hpp"

#include <algorithm>
#include <cmath>

#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "ascii.hpp"
#include "entity_tree_walk.hpp"

namespace plum::dev {
namespace {

constexpr std::string_view kFolded = "\xE2\x80\xBA";    // U+203A, as the tree view's arrows
constexpr std::string_view kUnfolded = "\xE2\x8C\x84";  // U+2304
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

void setTip(flecs::entity e, const std::string& text) {
  if (e.get<Tooltip>().text != text) {
    e.ensure<Tooltip>().text = text;
  }
}

namespace {

void setTextColor(flecs::entity label, ThemeColor color) {
  if (label.get<Themed>().text != color) {
    label.ensure<Themed>().text = color;
    label.modified<Themed>();
  }
}

}  // namespace

void setAvailable(flecs::entity button, bool available) {
  setTextColor(button.get<Button>().label, available ? ThemeColor::Text : ThemeColor::TextDim);
}

void setRole(flecs::entity button, ThemeColor role) {
  if (button.get<Themed>().box != role) {
    button.ensure<Themed>().box = role;
    button.modified<Themed>();
  }
  setTextColor(button.get<Button>().label, role == ThemeColor::Accent || role == ThemeColor::Danger ? ThemeColor::TextOnAccent : ThemeColor::Text);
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

Foldable makeFoldable(flecs::entity parent, const std::string& title, float textSize, ThemeColor color,
                      std::set<flecs::entity_t>& folded, flecs::entity_t key) {
  Foldable parts;
  parts.section =
      spawn(parent, LayoutContainer{.direction = LayoutDirection::Column, .gap = 3, .align = LayoutAlign::Stretch});
  parts.header = spawn(
      parts.section,
      LayoutContainer{.direction = LayoutDirection::Row, .padding = {6, 3, 4, 3}, .gap = 6, .align = LayoutAlign::Center},
      BoxVisual{}, Themed{.box = color, .interactive = true, .radius = ThemeRadius::Control}, Interactive{});
  const bool isFolded = folded.contains(key);
  // The arrow and the title in a row of their own: they stay together where the header wraps.
  const flecs::entity heading =
      spawn(parts.header, LayoutContainer{.direction = LayoutDirection::Row, .gap = 6, .align = LayoutAlign::Center},
            LayoutItem{SizeRule::grow(), SizeRule::fit()});
  const flecs::entity arrow =
      makeLabel(heading, std::string{isFolded ? kFolded : kUnfolded}, textSize, ThemeColor::TextDim);
  arrow.set<LayoutItem>({SizeRule::fixed(std::round(textSize)), SizeRule::fit()});
  parts.title = makeLabel(heading, title, textSize, ThemeColor::Text);
  parts.title.set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
  parts.title.ensure<TextVisual>().wrap = true;
  parts.body = spawn(parts.section, LayoutContainer{.direction = LayoutDirection::Column, .padding = {6, 0, 0, 4}, .gap = 3, .align = LayoutAlign::Stretch});
  if (isFolded) {
    parts.body.add<Hidden>();
  }
  parts.header.observe<Click>([&folded, key, body = parts.body, arrow](Click& click) {
    if (click.handled) {
      return;
    }
    click.handled = true;
    const bool fold = !folded.contains(key);
    if (fold) {
      folded.insert(key);
      body.add<Hidden>();
    } else {
      folded.erase(key);
      body.remove<Hidden>();
    }
    setText(arrow, std::string{fold ? kFolded : kUnfolded});
  });
  return parts;
}

bool isShown(flecs::entity e) { return e.is_valid() && e.is_alive() && !detail::hiddenInTree(e); }

bool isOnPanel(flecs::entity panel, glm::vec2 at) {
  return isShown(panel) && detail::localInRect(panel, at).has_value();
}

flecs::entity makePinButton(flecs::entity parent, const PinButton& pin, float textSize) {
  const flecs::entity button =
      compose(makeButton(parent, pin.pinned ? "Unpin" : "Pin", {.textSize = textSize, .padding = {10.0F, 3.0F, 10.0F, 3.0F}}),
              Tooltip{.text = pin.pinned ? "Closes this tab: it stays on its entity until then"
                                         : "Opens another tab that stays on this entity while you select others"});
  button.observe<Click>([press = pin.press](Click&) { press(); });
  return button;
}

void showPage(flecs::entity page, std::string_view key) {
  flecs::entity tabs = page.parent();
  while (tabs.is_valid() && tabs.id() != 0 && !tabs.has<Tabs>()) {
    tabs = tabs.parent();
  }
  if (!tabs.is_valid() || tabs.id() == 0) {
    return;
  }
  const Tabs& shown = tabs.get<Tabs>();
  for (std::size_t i = 0; i < shown.labels.size(); ++i) {
    if (tabKey(shown, i) == key && shown.selected != static_cast<int>(i)) {
      tabs.ensure<Tabs>().selected = static_cast<int>(i);
      tabs.modified<Tabs>();
      return;
    }
  }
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
  const auto lower = [](char c) { return detail::lowerAscii(c); };
  return !std::ranges::search(text, part, {}, lower, lower).empty();
}

flecs::entity treeRowAt(flecs::entity tree, glm::vec2 at) {
  flecs::entity found;
  tree.children([&](flecs::entity row) {
    if (!found.is_valid() && row.has<TreeRow>() && detail::localInRect(row, at)) {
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
