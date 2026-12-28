// SPDX-License-Identifier: MPL-2.0
// LayoutTransition: children ease to where layout moves them, and to the size it gives them.
#include "layout_transition.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/window_viewport.hpp"
#include "plum/render/affine2d.hpp"
#include "entity_tree_walk.hpp"
#include "layout_store.hpp"

namespace plum {
namespace detail {
namespace {

using Child = LayoutTransitions::Child;
using Container = LayoutTransitions::Container;
using Offset = LayoutTransitions::Offset;

LayoutTransitions* transitionsOf(const flecs::world& world) {
  const LayoutTransitionsRef* ref = world.try_get<LayoutTransitionsRef>();
  return ref != nullptr ? ref->all.get() : nullptr;
}

bool differ(float a, float b) { return std::abs(a - b) > 0.01F; }

/// Finds children by id in the order they had, which mostly is the order they are asked for in.
class ChildrenBefore {
 public:
  explicit ChildrenBefore(const std::vector<Child>& children) : children_(children) {}

  const Child* find(flecs::entity_t id) {
    if (next_ < children_.size() && children_[next_].id == id) {
      return &children_[next_++];
    }
    if (places_.empty()) {
      for (std::size_t i = 0; i < children_.size(); ++i) {
        places_.emplace(children_[i].id, i);
      }
    }
    const auto found = places_.find(id);
    if (found == places_.end()) {
      return nullptr;
    }
    next_ = found->second + 1;
    return &children_[found->second];
  }

 private:
  const std::vector<Child>& children_;
  std::size_t next_{0};
  std::unordered_map<flecs::entity_t, std::size_t> places_;
};

// The size a container got from outside, and the one its content needs. Where something wraps, the
// height follows the width: the width is then the one the first pass gave, which knows no lines, and
// the height that of the lines. (In a wrapping column it is the other way round.)
struct ContainerSizes {
  glm::vec2 given{0.0F};
  glm::vec2 content{0.0F};
};

ContainerSizes sizesOf(const LayoutContainer& container, const LayoutNode& node, glm::vec2 size) {
  if (!node.wraps) {
    return {.given = size, .content = node.measured[0].content};
  }
  const int leads = container.wrap && container.columns.empty() && container.direction == LayoutDirection::Column ? 1 : 0;
  ContainerSizes sizes{.given = size, .content = node.measured[1].content};
  sizes.given[leads] = node.trialSize[leads];
  sizes.content[leads] = node.measured[0].content[leads];
  return sizes;
}

// Whether something in the container moved its children: it was measured again, and no other size it
// got is without a reason in its content. Else it was resized from outside.
bool changedInside(const Container& before, const Container& now) {
  if (now.layout == before.layout || now.viewport != before.viewport || now.scale != before.scale) {
    return false;
  }
  for (int axis = 0; axis < 2; ++axis) {
    if (differ(now.given[axis], before.given[axis]) && !differ(now.content[axis], before.content[axis])) {
      return false;
    }
  }
  return true;
}

// How far scrolling moved the children since: not by the part of the offset that went because the
// content got shorter, which is a move of layout's.
glm::vec2 scrolledBy(const Container& before, const Container& now, const ScrollState* state) {
  glm::vec2 by = now.scrolled - before.scrolled;
  for (int axis = 0; axis < 2; ++axis) {
    if (state != nullptr && by[axis] < 0.0F && state->offset[axis] >= state->maxOffset()[axis] &&
        state->maxOffset()[axis] < before.scrolled[axis]) {
      by[axis] = 0.0F;
    }
  }
  return by;
}

// Whether the entity is as wide as its own text, and not wider or narrower for another reason.
bool hugsText(flecs::entity entity, glm::vec2 size) {
  const LayoutNode* node = keptLayoutNode(entity);
  return node != nullptr && std::abs(node->measured[node->wraps ? 1 : 0].content.x - size.x) <= 1.0F;
}

// Whether the entity's right edge or its middle stays where it is, and not its left edge.
bool standsAtItsEnd(const Offset& offset, float still) {
  const float left = offset.from.x;
  const float right = offset.from.x + offset.sizeFrom.x;
  return std::abs(left) > still && (std::abs(right) <= still || std::abs(left + right) <= 2.0F * still);
}

struct Clock {
  double seconds{0.0};
  bool runs{false};  // without one nothing would ever arrive
};

Clock clockOf(const flecs::world& world) {
  const AnimationClock* clock = world.try_get<AnimationClock>();
  return clock != nullptr && clock->started && std::isfinite(clock->last.seconds) ? Clock{clock->last.seconds, true} : Clock{};
}

// Compares the places of a container's children with those of the last look.
void lookAt(flecs::entity entity, const LayoutTransition& transition, LayoutTransitions& all, Clock clock, float scale) {
  Container& before = all.containers[entity.id()];
  before.round = all.round;
  const LayoutContainer* container = entity.try_get<LayoutContainer>();
  const LayoutRect* rect = entity.try_get<LayoutRect>();
  const LayoutNode* node = container != nullptr && rect != nullptr ? keptLayoutNode(entity) : nullptr;
  // What changes while nobody sees it is in its place when it is shown.
  if (node == nullptr || hiddenInTree(entity)) {
    before.known = false;
    before.children.clear();
    return;
  }
  const ContainerSizes sizes = sizesOf(*container, *node, rect->size);
  const ScrollState* scroll = entity.has<ScrollContainer>() ? entity.try_get<ScrollState>() : nullptr;
  const WindowViewport* viewport = windowRootOf(entity).try_get<WindowViewport>();
  Container now{.known = true,
                .layout = node->layout,
                .given = sizes.given,
                .content = sizes.content,
                .scrolled = scroll != nullptr ? glm::round(scroll->offset * scale) / scale : glm::vec2{0.0F},
                .viewport = viewport != nullptr ? viewport->size : glm::vec2{0.0F},
                .scale = scale,
                .children = {},
                .round = all.round};
  const bool changed = before.known && !node->pins && changedInside(before, now);
  const bool eases = changed && !all.skip && clock.runs && transition.seconds > 0.0F;
  const glm::vec2 scrolled = scrolledBy(before, now, scroll);
  const float still = 0.5F / scale;  // places are whole physical pixels
  now.children.reserve(before.children.size());
  ChildrenBefore children{before.children};
  bool began = false;
  entity.children([&](flecs::entity child) {
    const Transform2D* transform = isLayoutItem(child) ? child.try_get<Transform2D>() : nullptr;
    if (transform == nullptr) {
      return;
    }
    const glm::vec2 place = transform->position;
    const LayoutRect* own = child.try_get<LayoutRect>();
    const glm::vec2 size = own != nullptr ? own->size : glm::vec2{0.0F};
    now.children.push_back({child.id(), place, size});
    const Child* was = children.find(child.id());
    if (was == nullptr || child.has<BeingDragged>()) {
      return;  // its first place here, or not layout's
    }
    const auto running = all.offsets.find(child.id());
    const bool moves = running != all.offsets.end() && running->second.container == entity.id();
    const glm::vec2 left = was->place - scrolled - place;
    const glm::vec2 more = transition.sizes ? was->size - size : glm::vec2{0.0F};
    const glm::vec2 largest = glm::max(glm::abs(left), glm::abs(more));
    if (eases && std::max(largest.x, largest.y) > still) {
      Offset offset = moves ? running->second : Offset{};
      offset.container = entity.id();
      offset.now += left;
      offset.sizeNow += more;
      offset.round = all.round;
      offset.from = offset.now;
      offset.sizeFrom = offset.sizeNow;
      offset.text = child.has<TextVisual>();
      offset.hugsText = offset.text && hugsText(child, size);
      offset.textStands = offset.hugsText && standsAtItsEnd(offset, still);
      all.offsets[child.id()] = offset;
      began = true;
    } else if (moves && !(changed && all.skip)) {
      running->second.round = all.round;
    }
  });
  if (began) {
    // All that are on their way in here start together: the edge of one that grows and the one after
    // it keep their gap only while both have come equally far.
    for (const Child& child : now.children) {
      if (const auto on = all.offsets.find(child.id); on != all.offsets.end() && on->second.container == entity.id()) {
        on->second.from = on->second.now;
        on->second.sizeFrom = on->second.sizeNow;
        on->second.start = clock.seconds;
      }
    }
  }
  before = std::move(now);
}

void lookAtContainers(const flecs::world& world, LayoutTransitions& all, Clock clock, float scale) {
  PLUM_ZONE_SCOPED;
  ++all.round;
  world.each([&](flecs::entity entity, const LayoutTransition& transition) { lookAt(entity, transition, all, clock, scale); });
  const auto gone = [&all](const auto& entry) { return entry.second.round != all.round; };
  std::erase_if(all.containers, gone);
  std::erase_if(all.offsets, gone);
}

// Everything on its way to where it is at this time.
void advance(const flecs::world& world, LayoutTransitions& all, Clock clock) {
  flecs::entity_t container = 0;
  const LayoutTransition* transition = nullptr;
  std::erase_if(all.offsets, [&](auto& entry) {
    Offset& offset = entry.second;
    if (offset.container != container) {
      container = offset.container;
      const flecs::entity entity{world, container};
      transition = entity.is_alive() ? entity.try_get<LayoutTransition>() : nullptr;
    }
    if (transition == nullptr || !clock.runs || !(transition->seconds > 0.0F)) {
      return true;
    }
    const float progress = std::max(static_cast<float>(clock.seconds - offset.start) / transition->seconds, 0.0F);
    if (progress >= 1.0F) {
      return true;
    }
    const float left = 1.0F - (transition->ease ? transition->ease(progress) : progress);
    offset.now = offset.from * left;
    offset.sizeNow = transition->sizes ? offset.sizeFrom * left : glm::vec2{0.0F};
    return false;
  });
}

}  // namespace

const LayoutTransitions* runningTransitions(const flecs::world& world) {
  const LayoutTransitions* all = transitionsOf(world);
  return all != nullptr && !all->offsets.empty() ? all : nullptr;
}

glm::vec2 layoutOffset(flecs::entity child) {
  const LayoutTransitions* all = runningTransitions(child.world());
  return all != nullptr ? all->offsetOf(child.id()) : glm::vec2{0.0F};
}

void stopLayoutTransition(flecs::entity child) {
  if (LayoutTransitions* all = transitionsOf(child.world()); all != nullptr) {
    all->offsets.erase(child.id());
  }
}

namespace {

// The container's children as last looked at, if it has a transition.
std::vector<Child>* placesAround(flecs::entity child) {
  LayoutTransitions* all = transitionsOf(child.world());
  if (all == nullptr || all->containers.empty()) {
    return nullptr;
  }
  const auto container = all->containers.find(child.parent().id());
  return container != all->containers.end() ? &container->second.children : nullptr;
}

}  // namespace

void easeFromHere(flecs::entity child) {
  std::vector<Child>* places = placesAround(child);
  const Transform2D* transform = child.try_get<Transform2D>();
  if (places == nullptr || transform == nullptr) {
    return;
  }
  if (const auto found = std::ranges::find(*places, child.id(), &Child::id); found != places->end()) {
    found->place = transform->position;
  }
}

void forgetLayoutPlace(flecs::entity child) {
  if (std::vector<Child>* places = placesAround(child); places != nullptr) {
    std::erase_if(*places, [&child](const Child& c) { return c.id == child.id(); });
  }
}

void keepLayoutPlaces(flecs::entity container, flecs::entity scroller) {
  LayoutTransitions* all = transitionsOf(container.world());
  if (all == nullptr || all->containers.empty()) {
    return;
  }
  for (flecs::entity e = container; e.id() != 0; e = e.parent()) {
    if (const auto found = all->containers.find(e.id()); found != all->containers.end()) {
      found->second.known = false;  // what is on its way goes on
    }
    if (e == scroller) {
      return;
    }
  }
}

glm::mat3 settledTransform(flecs::entity entity, flecs::entity ancestor) {
  glm::mat3 transform{1.0F};
  for (flecs::entity e = entity; e.id() != 0 && e != ancestor; e = e.parent()) {
    if (const Transform2D* own = e.try_get<Transform2D>()) {
      transform = affine2D(own->position, own->rotation, own->scale) * transform;
    }
  }
  return transform;
}

void registerLayoutTransitions(const flecs::world& world) {
  world.component<LayoutTransition>();
  world.component<LayoutTransitionsRef>();
  if (!world.has<LayoutTransitionsRef>()) {
    world.set<LayoutTransitionsRef>({std::make_shared<LayoutTransitions>()});
  }
  // The observers hold the data themselves: looking the singleton up while the world is
  // destroyed would register it again.
  const std::shared_ptr<LayoutTransitions> all = world.get<LayoutTransitionsRef>().all;
  world.observer("LayoutTransitionAddedOrRemoved")
      .with<LayoutTransition>()
      .event(flecs::OnAdd)
      .event(flecs::OnRemove)
      .each([all](flecs::iter&, std::size_t) { all->look = true; });
  // Hiding a window lays nothing out, and what is hidden is not on its way.
  world.observer("LayoutTransitionHiddenOrShown")
      .with<Hidden>()
      .event(flecs::OnAdd)
      .event(flecs::OnRemove)
      .each([all](flecs::iter&, std::size_t) { all->look = all->look || !all->containers.empty(); });
}

}  // namespace detail

std::optional<glm::vec2> seenSize(flecs::entity entity) {
  const LayoutRect* rect = entity.try_get<LayoutRect>();
  if (rect == nullptr) {
    return std::nullopt;
  }
  const detail::LayoutTransitions::Offset* offset = detail::resizing(detail::runningTransitions(entity.world()), entity);
  return offset != nullptr ? offset->seen(rect->size) : rect->size;
}

void skipLayoutTransitions(const flecs::world& world) {
  if (detail::LayoutTransitions* all = detail::transitionsOf(world); all != nullptr && !all->containers.empty()) {
    all->skip = true;
  }
}

void updateLayoutTransitions(const flecs::world& world, const IRenderer& renderer) {
  detail::LayoutTransitions* all = detail::transitionsOf(world);
  if (all == nullptr || (all->containers.empty() && !all->look)) {
    return;
  }
  PLUM_ZONE_SCOPED;
  const detail::Clock clock = detail::clockOf(world);
  const LayoutCacheStats* stats = world.try_get<LayoutCacheStats>();
  const std::uint64_t laidOut = stats != nullptr ? stats->laidOut : 0;
  if (all->look || laidOut != all->laidOut) {
    all->look = false;
    all->laidOut = laidOut;
    // First to where they are by now: a move that starts over in every frame (next to something that
    // grows bit by bit) would else not get any further.
    detail::advance(world, *all, clock);
    detail::lookAtContainers(world, *all, clock, renderer.contentScale() > 0.0F ? renderer.contentScale() : 1.0F);
  }
  all->skip = false;
  if (!all->offsets.empty()) {
    detail::advance(world, *all, clock);
    // One more after the last has arrived: popups follow where their owner was a frame ago.
    requestFrame(world);
  }
}

}  // namespace plum
