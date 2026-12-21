// SplitPane: panes side by side or stacked, with dividers that share the room between them.
//
// The panes get percent rules in the proportions of the ratios that add up to 100%, and the
// dividers fixed sizes: the row overflows by the dividers' total, and layout takes that from
// the panes in proportion to their sizes (shrink 1), so each pane ends up exactly
// ratio x (room - dividers) while no pane is at its minimum.
#include "widget_parts.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/theme.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace {

constexpr float kKeyStep = 16.0F;  // pixels an arrow key moves a focused divider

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
  const WorldTransform2D* world = split.try_get<WorldTransform2D>();
  if (world == nullptr || std::abs(glm::determinant(world->matrix)) < 1e-12F) {
    return 0.0F;
  }
  const glm::vec2 local{glm::inverse(world->matrix) * glm::vec3{position, 1.0F}};
  return local[axisOf(split.get<SplitPane>())];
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
  s.ratios = std::move(ratios);
  split.modified<SplitPane>();
  split.emit<SplitResized>({.before = between.before});
}

flecs::entity makeDivider(flecs::entity split) {
  const flecs::entity divider = split.world()
                                    .entity()
                                    .child_of(split)
                                    .add<WidgetPart>()
                                    .set<SplitDivider>({})
                                    .set<Transform2D>({})
                                    .add<Interactive>()
                                    .add<TracksPointer>()
                                    .add<Focusable>();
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
    const SplitDivider& between = divider.get<SplitDivider>();
    const std::vector<flecs::entity> panes = panesOf(split);
    if (between.after >= static_cast<int>(panes.size())) {
      return;
    }
    const int axis = axisOf(split.get<SplitPane>());
    const flecs::entity before = panes[static_cast<std::size_t>(between.before)];
    const flecs::entity after = panes[static_cast<std::size_t>(between.after)];
    const float along = pointerAlong(split, held.position);
    if (!divider.get<DividerDrag>().held) {  // the press: where it started
      divider.set<DividerDrag>(
          {.before = sizeAlong(before, axis), .after = sizeAlong(after, axis), .pointer = along, .held = true});
    }
    const DividerDrag start = divider.get<DividerDrag>();
    moveDivider(split, divider, start.before, start.after, start.before + (along - start.pointer));
    if (held.released) {
      divider.ensure<DividerDrag>().held = false;
    }
  });
  divider.observe<KeyInput>([split, divider](KeyInput& input) {
    if (input.event.action == KeyAction::Release) {
      return;
    }
    const bool vertical = split.get<SplitPane>().vertical;
    float step = 0.0F;
    if (input.event.key == (vertical ? Key::Up : Key::Left)) {
      step = -kKeyStep;
    } else if (input.event.key == (vertical ? Key::Down : Key::Right)) {
      step = kKeyStep;
    } else {
      return;
    }
    input.handled = true;
    const SplitDivider& between = divider.get<SplitDivider>();
    const std::vector<flecs::entity> panes = panesOf(split);
    if (between.after >= static_cast<int>(panes.size())) {
      return;
    }
    const int axis = vertical ? 1 : 0;
    const float before = sizeAlong(panes[static_cast<std::size_t>(between.before)], axis);
    const float after = sizeAlong(panes[static_cast<std::size_t>(between.after)], axis);
    moveDivider(split, divider, before, after, before + step);
  });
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

void setUpSplitPane(flecs::entity split) { split.add<SplitPaneReady>(); }

void updateSplitPane(flecs::entity split) {
  const SplitPane s = split.get<SplitPane>();
  const int axis = axisOf(s);
  const LayoutContainer container{.direction = s.vertical ? LayoutDirection::Column : LayoutDirection::Row,
                                  .align = LayoutAlign::Stretch};
  // Layout inputs written here are marked by hand: after the event handlers only marked
  // roots are laid out again (widget_parts.hpp, setLabel).
  bool changed = false;
  if (const LayoutContainer* now = split.try_get<LayoutContainer>(); now == nullptr || !(*now == container)) {
    split.set<LayoutContainer>(container);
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
    LayoutItem item = pane.has<LayoutItem>() ? pane.get<LayoutItem>() : LayoutItem{};
    const LayoutItem before = item;
    const SizeRule share = SizeRule::percent(100.0F * ratioOf(s, static_cast<std::size_t>(i)) / total);
    (axis == 0 ? item.width : item.height) = share;
    item.minSize[axis] = s.minPane;
    item.shrink = 1.0F;
    if (!pane.has<LayoutItem>() || !(item == before)) {
      pane.set<LayoutItem>(item);
      changed = true;
    }
  }
  for (const flecs::entity divider : dividers) {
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
        }
      });
      changed = true;
    }
  }
  if (changed) {
    markLayoutDirty(split);
  }
}

}  // namespace detail

}  // namespace plum
