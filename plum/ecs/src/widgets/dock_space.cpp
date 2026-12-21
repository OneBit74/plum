// DockSpace: a tree of SplitPanes whose leaves are stacks (detachable Tabs); tabs dropped
// on a stack's edge split it, dropped inside join it; emptied stacks and one-pane splits go.
#include "widget_parts.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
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
    // The pointer in whichever of the application's windows it is over (a tab dragged
    // from a torn-off window over the dock's window shows the zone there).
    const flecs::entity window{dock.world().get_world().c_ptr(), pointer.window};
    if (owner == nullptr || !alive(owner->owner) || owner->owner.get<Tabs>().group != group || !window.is_alive()) {
      return;
    }
    const DockZone zone = dockZoneAt(owner->owner, toScreen(window, pointer.position));
    if (zone.stack.is_valid() && !zone.nothing && dockOf(zone.stack) == dock) {
      zoneStack = zone.stack;
      zoneSide = zone.side;
    }
  });
  placePreview(dock, zoneStack, zoneSide);
}

}  // namespace detail

namespace {

void saveNode(flecs::entity node, std::vector<std::string>& out) {
  if (const Tabs* tabs = node.try_get<Tabs>(); tabs != nullptr) {
    out.emplace_back("stack");
    const bool chosen = tabs->selected >= 0 && tabs->selected < static_cast<int>(tabs->labels.size());
    out.push_back(chosen ? tabKey(*tabs, static_cast<std::size_t>(tabs->selected)) : std::string{});
    out.push_back(std::to_string(tabs->labels.size()));
    for (std::size_t i = 0; i < tabs->labels.size(); ++i) {
      out.push_back(tabKey(*tabs, i));
    }
    return;
  }
  const std::vector<flecs::entity> panes = splitPanes(node);
  const std::vector<float> ratios = fullRatios(node);
  out.emplace_back("split");
  out.emplace_back(node.get<SplitPane>().vertical ? "column" : "row");
  out.push_back(std::to_string(panes.size()));
  for (std::size_t i = 0; i < panes.size(); ++i) {
    char share[32];
    std::snprintf(share, sizeof share, "%.6g", static_cast<double>(ratios[i]));
    out.emplace_back(share);
    saveNode(panes[i], out);
  }
}

// A parsed tree node: a stack (keys, selected key) or a split (vertical, shares, children).
struct SavedNode {
  bool split{false};
  bool vertical{false};
  std::vector<float> shares;
  std::vector<SavedNode> children;
  std::vector<std::string> keys;
  std::string selected;
};

bool parseCount(const std::vector<std::string>& tokens, std::size_t& at, std::size_t& count) {
  if (at >= tokens.size()) {
    return false;
  }
  char* end = nullptr;
  const long value = std::strtol(tokens[at].c_str(), &end, 10);
  if (end == tokens[at].c_str() || *end != '\0' || value < 0 || value > 1000) {
    return false;
  }
  count = static_cast<std::size_t>(value);
  ++at;
  return true;
}

bool parseNode(const std::vector<std::string>& tokens, std::size_t& at, SavedNode& node, int depth) {
  if (at >= tokens.size() || depth > 32) {
    return false;
  }
  const std::string kind = tokens[at++];
  std::size_t count = 0;
  if (kind == "stack") {
    if (at >= tokens.size()) {
      return false;
    }
    node.selected = tokens[at++];
    if (!parseCount(tokens, at, count) || at + count > tokens.size()) {
      return false;
    }
    node.keys.assign(tokens.begin() + static_cast<std::ptrdiff_t>(at), tokens.begin() + static_cast<std::ptrdiff_t>(at + count));
    at += count;
    return true;
  }
  if (kind != "split" || at >= tokens.size()) {
    return false;
  }
  node.split = true;
  node.vertical = tokens[at++] == "column";
  if (!parseCount(tokens, at, count)) {
    return false;
  }
  for (std::size_t i = 0; i < count; ++i) {
    if (at >= tokens.size()) {
      return false;
    }
    const float share = std::strtof(tokens[at++].c_str(), nullptr);
    node.shares.push_back(std::isfinite(share) && share > 0.0F ? share : 1.0F);
    node.children.emplace_back();
    if (!parseNode(tokens, at, node.children.back(), depth + 1)) {
      return false;
    }
  }
  return true;
}

// Where a tab of the application's tree is now.
struct BuiltTab {
  flecs::entity page;
  std::string label;
  std::string key;
  flecs::entity stack;  // the stack it was built into (its options are copied)
  bool placed{false};
  flecs::entity placedIn;  // the restored stack it went to
};

flecs::entity freshStack(flecs::world& world, const Tabs& options) {
  return world.entity().set<Tabs>({.size = options.size,
                                   .vertical = options.vertical,
                                   .closable = options.closable,
                                   .reorderable = options.reorderable,
                                   .detachable = true,
                                   .group = options.group});
}

void addTab(flecs::entity stack, BuiltTab& tab) {
  tab.page.child_of(stack);
  setShown(tab.page, true);
  Tabs& t = stack.ensure<Tabs>();
  t.labels.push_back(tab.label);
  t.keys.push_back(tab.key);
  tab.placed = true;
  tab.placedIn = stack;
}

// Builds `node` from the tabs in `built` (marking them placed); invalid when it holds none.
// `share`: the node's share in its parent, set on the split around it by the caller.
flecs::entity buildNode(flecs::world& world, const SavedNode& node, std::vector<BuiltTab>& built) {
  if (!node.split) {
    flecs::entity stack;
    for (const std::string& key : node.keys) {
      const auto found = std::ranges::find_if(built, [&key](const BuiltTab& t) { return !t.placed && t.key == key; });
      if (found == built.end()) {
        continue;  // gone from the application
      }
      if (!stack.is_valid()) {
        stack = freshStack(world, found->stack.get<Tabs>());
      }
      addTab(stack, *found);
    }
    if (stack.is_valid()) {
      Tabs& t = stack.ensure<Tabs>();
      const auto chosen = std::ranges::find(t.keys, node.selected);
      t.selected = chosen == t.keys.end() ? 0 : static_cast<int>(chosen - t.keys.begin());
      stack.modified<Tabs>();
      resetItem(stack);
    }
    return stack;
  }
  std::vector<flecs::entity> children;
  std::vector<float> shares;
  for (std::size_t i = 0; i < node.children.size(); ++i) {
    const flecs::entity child = buildNode(world, node.children[i], built);
    if (child.is_valid()) {
      children.push_back(child);
      shares.push_back(node.shares[i]);
    }
  }
  if (children.size() == 1) {
    return children.front();  // a split of one: the pane itself
  }
  if (children.empty()) {
    return {};
  }
  const flecs::entity split = world.entity().set<SplitPane>({.vertical = node.vertical, .ratios = shares});
  resetItem(split);
  for (const flecs::entity child : children) {
    child.child_of(split);
  }
  return split;
}

bool anyKey(const SavedNode& node, const std::vector<BuiltTab>& built) {
  for (const std::string& key : node.keys) {
    if (std::ranges::any_of(built, [&key](const BuiltTab& t) { return t.key == key; })) {
      return true;
    }
  }
  return std::ranges::any_of(node.children, [&built](const SavedNode& child) { return anyKey(child, built); });
}

}  // namespace

namespace detail {

std::vector<std::string> saveDockLayout(flecs::entity dock) {
  std::vector<std::string> tokens;
  dock.children([&tokens](flecs::entity child) {
    if (tokens.empty() && (child.has<Tabs>() || child.has<SplitPane>()) && !child.has<Floating>()) {
      saveNode(child, tokens);
    }
  });
  return tokens;
}

void restoreDockLayout(flecs::entity dock, const std::vector<std::string>& tokens) {
  SavedNode saved;
  std::size_t at = 0;
  if (!parseNode(tokens, at, saved, 0) || at != tokens.size()) {
    return;
  }
  // The tabs as the application built them, and its tree's root.
  std::vector<BuiltTab> built;
  std::vector<flecs::entity> roots;
  dock.children([&roots](flecs::entity child) {
    if ((child.has<Tabs>() || child.has<SplitPane>()) && !child.has<Floating>()) {
      roots.push_back(child);
    }
  });
  for (const flecs::entity stack : stacksOf(dock)) {
    const Tabs& tabs = stack.get<Tabs>();
    const std::vector<flecs::entity> pages = tabPages(stack);
    for (std::size_t i = 0; i < tabs.labels.size() && i < pages.size(); ++i) {
      built.push_back({.page = pages[i], .label = tabs.labels[i], .key = tabKey(tabs, i), .stack = stack, .placedIn = {}});
    }
  }
  if (built.empty() || !anyKey(saved, built)) {
    return;
  }
  flecs::world world = dock.world().get_world();
  const flecs::entity root = buildNode(world, saved, built);
  if (!root.is_valid()) {
    return;
  }
  // Tabs the saved layout does not know (new in this version) join the stack of the
  // nearest tab they were built with (the one before them, else after them), else the
  // first stack.
  std::vector<flecs::entity> fresh;
  collectStacks(root, fresh);
  if (root.has<Tabs>()) {
    fresh.insert(fresh.begin(), root);
  }
  for (std::size_t i = 0; i < built.size(); ++i) {
    if (built[i].placed || fresh.empty()) {
      continue;
    }
    flecs::entity near;
    for (std::size_t j = i; j-- > 0 && !near.is_valid();) {
      if (built[j].stack == built[i].stack && built[j].placed) {
        near = built[j].placedIn;
      }
    }
    for (std::size_t j = i + 1; j < built.size() && !near.is_valid(); ++j) {
      if (built[j].stack == built[i].stack && built[j].placed) {
        near = built[j].placedIn;
      }
    }
    addTab(near.is_valid() ? near : fresh.front(), built[i]);
  }
  for (const flecs::entity old : roots) {
    old.destruct();  // emptied: every page moved into the new tree
  }
  root.child_of(dock);
  markLayoutDirty(dock);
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
