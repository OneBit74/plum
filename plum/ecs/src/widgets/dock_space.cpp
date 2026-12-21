// DockSpace: a tree of SplitPanes whose leaves are stacks (detachable Tabs); tabs dropped
// on a stack's edge split it, dropped inside join it; emptied stacks and one-pane splits go.
#include "widget_parts.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "plum/ecs/after_events.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"

namespace plum {

using namespace detail;

namespace {

// The part of a stack's edge (as a fraction of its size) that docks beside it.
constexpr float kEdge = 0.25F;

flecs::entity dockOf(flecs::entity stack) { return dockSpaceOf(stack); }

}  // namespace

flecs::entity detail::dockSpaceOf(flecs::entity stack) {
  for (flecs::entity e = stack.parent(); e.id() != 0 && e.is_alive(); e = e.parent()) {
    if (e.has<DockSpace>()) {
      return e;
    }
    if (!e.has<SplitPane>()) {
      return {};
    }
  }
  return {};
}

namespace {

void collectStacks(flecs::entity node, std::vector<flecs::entity>& stacks) {
  node.children([&stacks](flecs::entity child) {
    if (child.has<Tabs>()) {
      stacks.push_back(child);
    } else if (child.has<SplitPane>()) {
      collectStacks(child, stacks);
    }
  });
}

std::vector<flecs::entity> stacksOf(flecs::entity dock) {
  std::vector<flecs::entity> stacks;
  collectStacks(dock, stacks);
  return stacks;
}

// The area of `side` in a stack's own coordinates.
ClipRect zoneRect(DockSide side, glm::vec2 size) {
  switch (side) {
    case DockSide::Left: return {{0.0F, 0.0F}, {size.x * 0.5F, size.y}};
    case DockSide::Right: return {{size.x * 0.5F, 0.0F}, size};
    case DockSide::Top: return {{0.0F, 0.0F}, {size.x, size.y * 0.5F}};
    case DockSide::Bottom: return {{0.0F, size.y * 0.5F}, size};
    case DockSide::Center: break;
  }
  return {{0.0F, 0.0F}, size};
}

// A fresh LayoutItem for a node that changes parent (its old split's rule along that
// split's axis must not stay across the new one's).
void resetItem(flecs::entity node) { node.set<LayoutItem>({SizeRule::grow(), SizeRule::grow()}); }

// The index of `pane` among the panes of `split` (-1: none).
int paneIndex(flecs::entity split, flecs::entity pane) {
  const std::vector<flecs::entity> panes = splitPanes(split);
  const auto found = std::ranges::find(panes, pane);
  return found == panes.end() ? -1 : static_cast<int>(found - panes.begin());
}

// The ratios of `split` with one entry per pane (missing: 1).
std::vector<float> fullRatios(flecs::entity split) {
  const SplitPane& s = split.get<SplitPane>();
  std::vector<float> ratios = s.ratios;
  ratios.resize(splitPanes(split).size(), 1.0F);
  for (float& r : ratios) {
    r = std::isfinite(r) && r > 0.0F ? r : 1.0F;
  }
  return ratios;
}

// Removes the empty stack `stack` from its split; a split left with one pane gives its
// place to that pane.
void removeStack(flecs::entity stack) {
  const flecs::entity split = stack.parent();
  if (!split.has<SplitPane>()) {
    return;
  }
  std::vector<float> ratios = fullRatios(split);
  const int index = paneIndex(split, stack);
  if (index >= 0 && index < static_cast<int>(ratios.size())) {
    ratios.erase(ratios.begin() + index);
  }
  stack.destruct();
  split.ensure<SplitPane>().ratios = ratios;
  split.modified<SplitPane>();
  const std::vector<flecs::entity> left = splitPanes(split);
  if (left.size() == 1) {
    const flecs::entity only = left.front();
    placeBefore(only, split);  // into the split's parent, at its place (and its share)
    resetItem(only);
    split.destruct();
  }
}

void placePreview(flecs::entity dock, flecs::entity stack, DockSide side) {
  DockState& state = dock.ensure<DockState>();
  if (!stack.is_valid()) {
    if (alive(state.preview) && !state.preview.has<Hidden>()) {
      state.preview.add<Hidden>();
    }
    return;
  }
  const LayoutRect* rect = stack.try_get<LayoutRect>();
  if (rect == nullptr) {
    return;
  }
  if (!alive(state.preview)) {
    state.preview = dock.world()
                        .entity()
                        .add<WidgetPart>()
                        .add<DockPreview>()
                        .add<Floating>()
                        .set<Transform2D>({})
                        .set<BoxVisual>({})
                        .set<BorderVisual>({.width = 2.0F})
                        .set<DrawOrder>({.z = 100.0F});
  }
  const flecs::entity preview = state.preview;
  if (preview.parent() != dock) {
    preview.child_of(dock);
  }
  // Placed through the stack's transform relative to the dock (a turned stack's zone turns
  // with it), outside the stacks' own children.
  const WorldTransform2D* dockWorld = dock.try_get<WorldTransform2D>();
  const WorldTransform2D* stackWorld = stack.try_get<WorldTransform2D>();
  if (dockWorld == nullptr || stackWorld == nullptr || std::abs(glm::determinant(dockWorld->matrix)) < 1e-12F) {
    return;
  }
  const ClipRect area = zoneRect(side, rect->size);
  glm::mat3 offset{1.0F};
  offset[2] = glm::vec3{area.min, 1.0F};
  const Affine2DParts parts = decomposeAffine2D(glm::inverse(dockWorld->matrix) * stackWorld->matrix * offset);
  const glm::vec4 accent = themeOf(dock.world())[ThemeColor::Accent];
  preview.set<Transform2D>({.position = parts.translation, .rotation = parts.rotation, .scale = parts.scale});
  preview.set<BoxVisual>({.size = area.max - area.min, .color = {glm::vec3{accent}, 0.22F}, .pivot = {0.0F, 0.0F},
                          .cornerRadii = CornerRadii{4.0F}});
  preview.set<BorderVisual>(
      {.size = area.max - area.min, .width = 2.0F, .color = accent, .cornerRadii = CornerRadii{4.0F}});
  if (preview.has<Hidden>()) {
    preview.remove<Hidden>();
  }
}

}  // namespace

namespace detail {

DockZone dockZoneAt(flecs::entity from, glm::vec2 screen) {
  const std::string& group = from.get<Tabs>().group;
  DockZone found;
  from.world().each([&](flecs::entity dock, const DockSpace& space) {
    if (found.stack.is_valid() || space.group != group || hiddenInTree(dock)) {
      return;
    }
    for (const flecs::entity stack : stacksOf(dock)) {
      const WorldTransform2D* world = stack.try_get<WorldTransform2D>();
      const LayoutRect* rect = stack.try_get<LayoutRect>();
      if (world == nullptr || rect == nullptr || hiddenInTree(stack) ||
          std::abs(glm::determinant(world->matrix)) < 1e-12F) {
        continue;
      }
      const glm::vec2 point{glm::inverse(world->matrix) * glm::vec3{fromScreen(windowRootOf(stack), screen), 1.0F}};
      if (point.x < 0.0F || point.y < 0.0F || point.x > rect->size.x || point.y > rect->size.y) {
        continue;
      }
      // On the bar: the bar's own drop (into it at a place) or a reorder decides.
      const flecs::entity bar = tabBarOf(stack);
      if (const LayoutRect* barRect = alive(bar) ? bar.try_get<LayoutRect>() : nullptr; barRect != nullptr) {
        const glm::vec2 inBar{glm::inverse(bar.get<WorldTransform2D>().matrix) *
                              glm::vec3{fromScreen(windowRootOf(stack), screen), 1.0F}};
        if (inBar.x >= 0.0F && inBar.y >= 0.0F && inBar.x <= barRect->size.x && inBar.y <= barRect->size.y) {
          continue;
        }
      }
      // The nearest edge within its outer quarter, else the middle.
      const glm::vec2 u = point / glm::max(rect->size, glm::vec2{1.0F});
      const float edges[4] = {u.x, 1.0F - u.x, u.y, 1.0F - u.y};
      const DockSide sides[4] = {DockSide::Left, DockSide::Right, DockSide::Top, DockSide::Bottom};
      DockSide side = DockSide::Center;
      float nearest = kEdge;
      for (int i = 0; i < 4; ++i) {
        if (edges[i] < nearest) {
          nearest = edges[i];
          side = sides[i];
        }
      }
      const bool alone = from.get<Tabs>().labels.size() <= 1;
      found = {.stack = stack, .side = side, .nothing = stack == from && (side == DockSide::Center || alone)};
      return;
    }
  });
  return found;
}

void setUpDockSpace(flecs::entity dock) {
  dock.add<DockSpaceReady>();
  dock.set<DockState>({});
}

void updateDockSpace(flecs::entity dock) {
  const LayoutContainer container{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch};
  if (const LayoutContainer* now = dock.try_get<LayoutContainer>(); now == nullptr || !(*now == container)) {
    dock.set<LayoutContainer>(container);
    markLayoutDirty(dock);
  }
  // Stacks emptied by moves go (the last one stays).
  std::vector<flecs::entity> stacks = stacksOf(dock);
  for (const flecs::entity stack : stacks) {
    if (alive(stack) && stack.get<Tabs>().labels.empty() && stacksOf(dock).size() > 1) {
      removeStack(stack);
      markLayoutDirty(dock);
    }
  }
  // The tree's root fills the dock space.
  dock.children([](flecs::entity child) {
    if ((child.has<Tabs>() || child.has<SplitPane>()) && !child.has<Floating>()) {
      const LayoutItem* item = child.try_get<LayoutItem>();
      if (item == nullptr || item->width != SizeRule::grow() || item->height != SizeRule::grow()) {
        child.set<LayoutItem>({SizeRule::grow(), SizeRule::grow()});
        markLayoutDirty(child);
      }
    }
  });
  // The area a torn-off tab of the group would take, over the stack under the pointer.
  const std::string& group = dock.get<DockSpace>().group;
  const PointerPosition pointer = dock.world().get<PointerPosition>();
  flecs::entity zoneStack;
  DockSide zoneSide = DockSide::Center;
  dock.world().each([&](flecs::entity tab, const Tab&) {
    if (zoneStack.is_valid() || !tab.has<TearingOff>() || !pointer.inside) {
      return;
    }
    const flecs::entity bar = tab.parent();
    const TabBar* owner = bar.is_valid() ? bar.try_get<TabBar>() : nullptr;
    if (owner == nullptr || !alive(owner->owner) || owner->owner.get<Tabs>().group != group ||
        pointer.window != windowRootOf(tab).id()) {
      return;
    }
    const DockZone zone = dockZoneAt(owner->owner, toScreen(tab, pointer.position));
    if (zone.stack.is_valid() && !zone.nothing && dockOf(zone.stack) == dock) {
      zoneStack = zone.stack;
      zoneSide = zone.side;
    }
  });
  placePreview(dock, zoneStack, zoneSide);
}

}  // namespace detail

bool dockTab(flecs::entity tabs, int index, flecs::entity stack, DockSide side) {
  if (!alive(tabs) || !alive(stack) || !tabs.has<Tabs>() || !stack.has<Tabs>() || !dockOf(stack).is_valid()) {
    return false;
  }
  const int count = static_cast<int>(tabs.get<Tabs>().labels.size());
  if (index < 0 || index >= count || (stack == tabs && (side == DockSide::Center || count == 1))) {
    return false;
  }
  flecs::world world = tabs.world().get_world();
  if (side == DockSide::Center) {
    return moveTab(tabs, index, stack, static_cast<int>(stack.get<Tabs>().labels.size()));
  }
  const bool vertical = side == DockSide::Top || side == DockSide::Bottom;
  const bool before = side == DockSide::Left || side == DockSide::Top;
  const flecs::entity parent = stack.parent();
  // A stack with the target's options and no tabs yet: moveTab fills it.
  const Tabs& options = stack.get<Tabs>();
  const flecs::entity fresh = world.entity().set<Tabs>({.size = options.size,
                                                       .vertical = options.vertical,
                                                       .closable = options.closable,
                                                       .reorderable = options.reorderable,
                                                       .detachable = true,
                                                       .group = options.group});
  if (!fresh.has<Tabs>()) {
    // Inside an event handler flecs defers operations (the new stack has no components
    // yet): all of it waits until the frame's events are delivered.
    fresh.destruct();
    const flecs::entity from{world.c_ptr(), tabs.id()};
    const flecs::entity to{world.c_ptr(), stack.id()};
    afterEvents(world, [from, index, to, side] { dockTab(from, index, to, side); });
    return true;
  }
  if (const SplitPane* split = parent.try_get<SplitPane>(); split != nullptr && split->vertical == vertical) {
    // Beside it in its split: the two share the stack's room.
    std::vector<float> ratios = fullRatios(parent);
    const int at = paneIndex(parent, stack);
    const float half = ratios[static_cast<std::size_t>(at)] * 0.5F;
    ratios[static_cast<std::size_t>(at)] = half;
    ratios.insert(ratios.begin() + at + (before ? 0 : 1), half);
    fresh.child_of(parent);
    before ? placeBefore(fresh, stack) : placeAfter(fresh, stack);
    resetItem(fresh);
    parent.ensure<SplitPane>().ratios = ratios;
    parent.modified<SplitPane>();
  } else {
    // A new split in the stack's place, holding both.
    const flecs::entity around = world.entity().set<SplitPane>({.vertical = vertical, .ratios = {1.0F, 1.0F}});
    placeBefore(around, stack);
    resetItem(around);
    stack.child_of(around);
    resetItem(stack);
    fresh.child_of(around);
    before ? placeBefore(fresh, stack) : placeAfter(fresh, stack);
    resetItem(fresh);
  }
  return moveTab(tabs, index, fresh, 0);
}

}  // namespace plum
