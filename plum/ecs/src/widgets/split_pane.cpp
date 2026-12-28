// SPDX-License-Identifier: MPL-2.0
// SplitPane: panes side by side or stacked, with dividers that share the room between them.
//
// The panes get percent rules in the proportions of the ratios that add up to 100%, and the
// dividers fixed sizes: the row overflows by the dividers' total, and layout takes that from
// the panes in proportion to their sizes (shrink 1), so each pane ends up exactly
// ratio x (room - dividers) while no pane is at its minimum.
#include "widget_parts.hpp"
#include "../double_click.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include "plum/ecs/animation.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/theme.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace {

constexpr float kDividerStep = 16.0F;  // pixels an arrow key moves a focused divider
constexpr float kDividerPage = 80.0F;  // PageUp and PageDown
constexpr float kClickWobble = 3.0F;  // pixels the pointer may move in a click

int axisOf(const SplitPane& split) { return split.vertical ? 1 : 0; }

std::vector<flecs::entity> panesOf(flecs::entity split) { return splitPanes(split); }

float ratioOf(const SplitPane& split, std::size_t pane) {
  const float r = pane < split.ratios.size() ? split.ratios[pane] : 1.0F;
  return std::isfinite(r) && r > 0.0F ? r : 1.0F;
}

float sizeAlong(flecs::entity e, int axis) {
  const LayoutRect* rect = e.is_valid() && e.is_alive() ? e.try_get<LayoutRect>() : nullptr;
  return rect != nullptr ? rect->size[axis] : 0.0F;
}

// The pointer along the split's axis in its own coordinates.
float pointerAlong(flecs::entity split, glm::vec2 position) {
  return toLocal(split, position).value_or(glm::vec2{0.0F})[axisOf(split.get<SplitPane>())];
}

// Gives the divider's two panes the sizes `before` + `after` = their sum now, `before`
// moved to `wanted` (kept above minPane on both sides), by writing their ratios.
void moveDivider(flecs::entity split, flecs::entity divider, float before, float after, float wanted) {
  const SplitDivider& between = divider.get<SplitDivider>();
  SplitPane& s = split.ensure<SplitPane>();
  const float total = before + after;
  if (total <= 0.0F || between.before < 0 || between.after <= between.before) {
    return;
  }
  const float lowest = std::min(s.minPane, total * 0.5F);
  const float placed = std::clamp(wanted, lowest, total - lowest);
  const auto pane = [](int i) { return static_cast<std::size_t>(i); };
  const std::size_t count = std::max(pane(between.after) + 1, s.ratios.size());
  std::vector<float> ratios(count);
  for (std::size_t i = 0; i < count; ++i) {
    ratios[i] = ratioOf(s, i);
  }
  const float shared = ratios[pane(between.before)] + ratios[pane(between.after)];
  ratios[pane(between.before)] = shared * placed / total;
  ratios[pane(between.after)] = shared - ratios[pane(between.before)];
  if (ratios == s.ratios) {
    return;
  }
  split.ensure<SplitShares>().current = ratios;
  s.ratios = std::move(ratios);
  split.modified<SplitPane>();
  split.emit<SplitResized>({.before = between.before});
}

// The divider's two panes' sizes along the axis; nothing while a pane is missing.
std::optional<glm::vec2> sizesBeside(flecs::entity split, flecs::entity divider) {
  const SplitDivider& between = divider.get<SplitDivider>();
  const std::vector<flecs::entity> panes = panesOf(split);
  if (between.before < 0 || between.after >= static_cast<int>(panes.size())) {
    return std::nullopt;
  }
  const int axis = axisOf(split.get<SplitPane>());
  return glm::vec2{sizeAlong(panes[static_cast<std::size_t>(between.before)], axis),
                   sizeAlong(panes[static_cast<std::size_t>(between.after)], axis)};
}

// A double click on a divider: every pane's share as the application made it.
void resetShares(flecs::entity split, flecs::entity divider) {
  const SplitShares& shares = split.get<SplitShares>();
  SplitPane& s = split.ensure<SplitPane>();
  if (s.ratios == shares.original) {
    return;
  }
  s.ratios = shares.original;
  split.ensure<SplitShares>().current = s.ratios;
  split.modified<SplitPane>();
  split.emit<SplitResized>({.before = divider.get<SplitDivider>().before});
}

void onDividerKey(flecs::entity split, flecs::entity divider, KeyInput& input) {
  if (!adjusts(input.event) || widgetOf<SplitPane>(split) == nullptr) {
    return;
  }
  float travel = 0.0F;
  if (const std::optional<LocalArrow> arrow = localArrow(divider, input.event.key)) {
    if (arrow->axis != axisOf(split.get<SplitPane>())) {
      return;
    }
    travel = arrow->sign * kDividerStep;
  } else {
    constexpr float kToTheEnd = 1e6F;  // moveDivider() stops it at the panes' smallest size
    switch (input.event.key) {
      case Key::PageUp:
        travel = -kDividerPage;
        break;
      case Key::PageDown:
        travel = kDividerPage;
        break;
      case Key::Home:
        travel = -kToTheEnd;
        break;
      case Key::End:
        travel = kToTheEnd;
        break;
      default:
        return;
    }
  }
  input.handled = true;
  if (const std::optional<glm::vec2> sizes = sizesBeside(split, divider)) {
    moveDivider(split, divider, sizes->x, sizes->y, sizes->x + travel);
  }
}

flecs::entity makeDivider(flecs::entity split) {
  const flecs::entity divider = split.world()
                                    .entity()
                                    .child_of(split)
                                    .add<WidgetPart>()
                                    .set<SplitDivider>({})
                                    .set<Transform2D>({})
                                    .add<TracksPointer>();
  makeAdjustable(divider);
  // The grab area is the divider's whole size; the thin line in its middle is what shows.
  split.world()
      .entity()
      .child_of(divider)
      .add<DividerLine>()
      .add<WidgetPart>()
      .set<Transform2D>({})
      .set<BoxVisual>({})
      .set<StateFrom>({divider})
      .set<Themed>({.box = ThemeColor::Border, .interactive = true});
  divider.set<DividerDrag>({});
  divider.observe<PointerHeld>([split, divider](PointerHeld& held) {
    if (widgetOf<SplitPane>(split) == nullptr) {
      return;
    }
    const std::optional<glm::vec2> sizes = sizesBeside(split, divider);
    if (!sizes) {
      return;
    }
    const float along = pointerAlong(split, held.position);
    DividerDrag drag = divider.get<DividerDrag>();
    if (!drag.held) {  // the press: where it started
      drag = {.before = sizes->x, .after = sizes->y, .pointer = along, .held = true, .lastClick = drag.lastClick};
    }
    const float travel = along - drag.pointer;
    drag.moved = drag.moved || std::abs(travel) > kClickWobble;
    bool twice = false;
    if (held.released) {
      drag.held = false;
      const double now = widgetSeconds(split.world());
      twice = !drag.moved && drag.lastClick >= 0.0 && now - drag.lastClick < kDoubleClickSeconds;
      drag.lastClick = drag.moved || twice ? -1.0 : now;
    }
    divider.ensure<DividerDrag>() = drag;
    if (drag.moved) {
      skipLayoutTransitions(split.world());  // it stays under the pointer
      moveDivider(split, divider, drag.before, drag.after, drag.before + travel);
    } else if (twice) {
      resetShares(split, divider);
    }
  });
  divider.observe<KeyInput>([split, divider](KeyInput& input) { onDividerKey(split, divider, input); });
  return divider;
}

}  // namespace

namespace detail {

std::vector<flecs::entity> splitPanes(flecs::entity split) {
  // Hidden ones included: ratios are indexed by them, so hiding a pane does not shift the
  // others' shares.
  std::vector<flecs::entity> panes;
  split.children([&panes](flecs::entity child) {
    if (!child.has<SplitDivider>() && !child.has<Floating>() && child.has<Transform2D>()) {
      panes.push_back(child);
    }
  });
  return panes;
}

void keepOriginalShares(flecs::entity split) {
  if (!split.has<SplitShares>()) {
    const std::vector<float> ratios = split.get<SplitPane>().ratios;
    split.set<SplitShares>({.original = ratios, .current = ratios});
  }
}

void restoreShares(flecs::entity split, std::vector<float> ratios) {
  keepOriginalShares(split);
  split.ensure<SplitShares>().current = ratios;
  split.ensure<SplitPane>().ratios = std::move(ratios);
  split.modified<SplitPane>();
}

std::optional<DividerPosition> dividerPosition(flecs::entity divider) {
  const flecs::entity split = divider.parent();
  if (!split.is_valid() || !split.has<SplitPane>()) {
    return std::nullopt;
  }
  const std::optional<glm::vec2> sizes = sizesBeside(split, divider);
  if (!sizes || sizes->x + sizes->y <= 0.0F) {
    return std::nullopt;
  }
  const float total = sizes->x + sizes->y;
  const float lowest = 100.0F * std::min(split.get<SplitPane>().minPane / total, 0.5F);
  return DividerPosition{.percent = 100.0F * sizes->x / total,
                         .lowest = lowest,
                         .highest = 100.0F - lowest,
                         .step = 100.0F * kDividerStep / total};
}

void setDividerPosition(flecs::entity divider, float percent) {
  const flecs::entity split = divider.parent();
  if (!split.is_valid() || !split.has<SplitPane>()) {
    return;
  }
  if (const std::optional<glm::vec2> sizes = sizesBeside(split, divider)) {
    moveDivider(split, divider, sizes->x, sizes->y, (sizes->x + sizes->y) * percent / 100.0F);
  }
}

void setUpSplitPane(flecs::entity split) {
  keepOriginalShares(split);
  split.add<SplitPaneReady>();
}

void updateSplitPane(flecs::entity split) {
  // A copy: components set below may move the split's.
  const SplitPane s = split.get<SplitPane>();  // NOLINT(performance-unnecessary-copy-initialization)
  if (split.get<SplitShares>().current != s.ratios) {  // set by code since
    split.set<SplitShares>({.original = s.ratios, .current = s.ratios});
  }
  const int axis = axisOf(s);
  const LayoutContainer container{.direction = s.vertical ? LayoutDirection::Column : LayoutDirection::Row,
                                  .align = LayoutAlign::Stretch};
  // Layout inputs written here are marked by hand: after the event handlers only marked
  // roots are laid out again (widget_parts.hpp, setLabel).
  bool changed = false;
  bool otherWay = false;  // than the panes were laid out by this
  if (const LayoutContainer* now = split.try_get<LayoutContainer>(); now == nullptr || !(*now == container)) {
    otherWay = now != nullptr && now->direction != container.direction;
    split.set<LayoutContainer>(container);
    noteKept(split, split.world().component<LayoutContainer>());
    changed = true;
  }

  // The visible panes and a divider between each two, in that order.
  const std::vector<flecs::entity> panes = panesOf(split);
  std::vector<int> shown;
  float total = 0.0F;
  for (std::size_t i = 0; i < panes.size(); ++i) {
    if (!panes[i].has<Hidden>()) {
      shown.push_back(static_cast<int>(i));
      total += ratioOf(s, i);
    }
  }
  std::vector<flecs::entity> dividers;
  split.children([&dividers](flecs::entity child) {
    if (child.has<SplitDivider>()) {
      dividers.push_back(child);
    }
  });
  otherWay = otherWay && !dividers.empty();
  const std::size_t needed = shown.empty() ? 0 : shown.size() - 1;
  while (dividers.size() > needed) {
    dividers.back().destruct();
    dividers.pop_back();
  }
  while (dividers.size() < needed) {
    dividers.push_back(makeDivider(split));
  }
  std::vector<flecs::entity_t> order;
  for (std::size_t k = 0; k < shown.size(); ++k) {
    order.push_back(panes[static_cast<std::size_t>(shown[k])].id());
    if (k + 1 < shown.size()) {
      const flecs::entity divider = dividers[k];
      const SplitDivider between{.before = shown[k], .after = shown[k + 1]};
      if (const SplitDivider& now = divider.get<SplitDivider>(); now.before != between.before || now.after != between.after) {
        divider.set<SplitDivider>(between);
      }
      const PointerShape shape = s.vertical ? PointerShape::ResizeVertical : PointerShape::ResizeHorizontal;
      if (const PointerCursor* cursor = divider.try_get<PointerCursor>(); cursor == nullptr || cursor->shape != shape) {
        divider.set<PointerCursor>({shape});
      }
      order.push_back(divider.id());
    }
  }
  std::vector<flecs::entity_t> current;
  std::vector<flecs::entity_t> rest;  // hidden panes and floating children keep their places after
  split.children([&](flecs::entity child) {
    const bool ordered = std::ranges::find(order, child.id()) != order.end();
    (ordered ? current : rest).push_back(child.id());
  });
  if (current != order) {
    order.insert(order.end(), rest.begin(), rest.end());
    const flecs::world world = split.world().get_world();
    ecs_set_child_order(world.c_ptr(), split.id(), order.data(), static_cast<std::int32_t>(order.size()));
    markLayoutDirty(split);  // a new order: no event tells layout
  }

  // Sizes: the panes' shares as percents of the room, the dividers fixed.
  for (const int i : shown) {
    const flecs::entity pane = panes[static_cast<std::size_t>(i)];
    if (!pane.has<ClipsOverflow>()) {
      noteWhatGives(pane, 0, [&] { pane.add<ClipsOverflow>(); });
    }
    LayoutItem item = pane.has<LayoutItem>() ? pane.get<LayoutItem>() : LayoutItem{};
    const LayoutItem before = item;
    const SizeRule share = SizeRule::percent(100.0F * ratioOf(s, static_cast<std::size_t>(i)) / total);
    (axis == 0 ? item.width : item.height) = share;
    item.minSize[axis] = s.minPane;
    item.shrink = 1.0F;
    if (otherWay) {  // the share and the smallest size it had along the old axis
      (axis == 0 ? item.height : item.width) = SizeRule{};
      item.minSize[1 - axis] = LayoutItem{}.minSize[1 - axis];
    }
    if (!pane.has<LayoutItem>() || !(item == before)) {
      noteWhatGives(pane, 0, [&] { pane.set<LayoutItem>(item); });
      noteKept(pane, pane.world().component<LayoutItem>(), {"width", "height", "minSize", "shrink"});
      markLayoutDirty(pane);  // its own kept sizes too, not only the split's
    }
  }
  for (const flecs::entity divider : dividers) {
    if (const Adjustable along{.horizontal = axis == 0, .vertical = axis == 1}; !(divider.get<Adjustable>() == along)) {
      divider.set<Adjustable>(along);
    }
    const LayoutItem item = axis == 0 ? LayoutItem{SizeRule::fixed(s.divider), SizeRule::grow()}
                                      : LayoutItem{SizeRule::grow(), SizeRule::fixed(s.divider)};
    if (!divider.has<LayoutItem>() || !(divider.get<LayoutItem>() == item)) {
      divider.set<LayoutItem>(item);
      // The line: one pixel across the divider's middle, as long as the divider.
      divider.set<LayoutContainer>({.direction = axis == 0 ? LayoutDirection::Row : LayoutDirection::Column,
                                    .align = LayoutAlign::Stretch, .justify = LayoutJustify::Center});
      divider.children([axis](flecs::entity line) {
        if (line.has<DividerLine>()) {
          line.set<LayoutItem>(axis == 0 ? LayoutItem{SizeRule::fixed(1.0F), SizeRule::grow()}
                                         : LayoutItem{SizeRule::grow(), SizeRule::fixed(1.0F)});
          markLayoutDirty(line);
        }
      });
      markLayoutDirty(divider);
    }
  }
  if (changed) {
    markLayoutDirty(split);
  }
}

}  // namespace detail

}  // namespace plum
