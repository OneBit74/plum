#include "snap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <optional>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/render/affine2d.hpp"
#include "clipping.hpp"
#include "stacking.hpp"

namespace engine {
namespace {

constexpr float kDegenerate = 1e-12F;

bool alive(flecs::entity entity) { return entity.id() != 0 && entity.is_alive(); }

// World transform of the nearest ancestor that has one (identity at the top).
glm::mat3 parentWorld(flecs::entity entity) {
  for (flecs::entity p = entity.parent(); p.id() != 0; p = p.parent()) {
    if (const WorldTransform2D* world = p.try_get<WorldTransform2D>()) {
      return world->matrix;
    }
  }
  return glm::mat3{1.0F};
}

glm::vec2 origin(const glm::mat3& world) { return glm::vec2{world[2]}; }

// The anchor's offset from the item's position, in its parent's space: R*S*anchor.
glm::vec2 anchorOffset(const Transform2D& transform, glm::vec2 anchor) {
  return glm::vec2{affine2D(glm::vec2{0.0F}, transform.rotation, transform.scale) * glm::vec3{anchor, 1.0F}};
}

// Items snapped to each point, leaving `except` out.
std::unordered_map<flecs::entity_t, int> occupants(flecs::world world, flecs::entity except) {
  std::unordered_map<flecs::entity_t, int> counts;
  world.query_builder().with<SnappedTo>(flecs::Wildcard).build().each([&](flecs::entity item) {
    if (item != except) {
      ++counts[item.target<SnappedTo>().id()];
    }
  });
  return counts;
}

struct Search {
  flecs::entity item;
  std::string_view kind;
  glm::vec2 anchorWorld;  // the item's anchor where the pointer alone would put it
  // Where the item goes when its anchor is on a point (window position): nullopt when that
  // breaks the drag's locks or limits.
  std::function<std::optional<glm::vec2>(glm::vec2)> place;
  std::optional<std::pair<std::uint8_t, std::uint16_t>> floor;  // the active modal's
  std::unordered_map<flecs::entity_t, int> occupied;

  // The best so far: relative distance, then draw order (layer, stack, z, scene order).
  bool found{false};
  float score{0.0F};
  std::tuple<std::uint8_t, std::uint16_t, float, std::uint32_t> order{};
  detail::SnapChoice choice{};
};

bool accepts(const SnapPoint& point, std::string_view kind) {
  return !kind.empty() && (point.accepts.empty() || point.accepts == kind);
}

// Mirrors pickSubtree() (and so the draw order): Hidden subtrees, the dragged subtree and
// points outside a clipping ancestor are left out.
void searchSubtree(flecs::entity entity, const glm::mat3& parent, std::vector<detail::ContainerClip>& clips,
                   std::uint32_t& sequence, Search& search, detail::StackScope scope) {
  if (entity.has<Hidden>() || entity == search.item) {
    return;
  }
  scope = detail::enterScope(entity, scope);
  const WorldTransform2D* own = entity.try_get<WorldTransform2D>();
  const glm::mat3& world = own != nullptr ? own->matrix : parent;
  const std::uint32_t mySequence = sequence++;

  const SnapPoint* point = entity.try_get<SnapPoint>();
  if (point != nullptr && accepts(*point, search.kind) && std::abs(glm::determinant(world)) >= kDegenerate) {
    const glm::vec2 at = origin(world);
    const auto full = [&] {
      const auto it = search.occupied.find(entity.id());
      return point->capacity > 0 && it != search.occupied.end() && it->second >= point->capacity;
    };
    const glm::vec2 local{glm::inverse(world) * glm::vec3{search.anchorWorld, 1.0F}};
    const float distance = glm::length(local);
    const EffectiveDrawOrder drawn = detail::orderIn(entity, scope);
    const bool belowModal = search.floor && std::pair{drawn.layer, drawn.stack} < *search.floor;
    const bool visible = std::ranges::all_of(clips, [&](const detail::ContainerClip& clip) { return clip.contains(at); });
    if (distance <= point->radius && visible && !belowModal && !full()) {
      const float score = point->radius > 0.0F ? distance / point->radius : 0.0F;
      const auto order = std::tuple{drawn.layer, drawn.stack, drawn.z, mySequence};
      if (!search.found || score < search.score || (score == search.score && order > search.order)) {
        if (const std::optional<glm::vec2> position = search.place(at)) {
          search.found = true;
          search.score = score;
          search.order = order;
          search.choice = {entity, *position};
        }
      }
    }
  }
  const std::optional<glm::vec2> clipSize = detail::childClipSize(entity);
  if (clipSize) {
    clips.push_back(detail::containerClip(world, glm::vec2{0.0F}, *clipSize, cornerRadiiOf(entity)));
  }
  entity.children([&](flecs::entity child) { searchSubtree(child, world, clips, sequence, search, scope); });
  if (clipSize) {
    clips.pop_back();
  }
}

}  // namespace

namespace {

bool isDescendant(flecs::entity entity, flecs::entity ancestor) {
  for (flecs::entity e = entity; e.id() != 0; e = e.parent()) {
    if (e == ancestor) {
      return true;
    }
  }
  return false;
}

}  // namespace

glm::vec2 snapAnchorOf(flecs::entity item) {
  if (const SnapAnchor* anchor = item.try_get<SnapAnchor>()) {
    const flecs::entity holder = anchor->entity;
    if (holder.id() == 0 || holder == item) {
      return anchor->local;
    }
    // A descendant's point, through both current world transforms (computed in the same
    // pass, so their relation is the one the item's own transform gives it).
    const WorldTransform2D* itemWorld = item.try_get<WorldTransform2D>();
    if (holder.is_alive() && isDescendant(holder, item) && itemWorld != nullptr &&
        std::abs(glm::determinant(itemWorld->matrix)) >= kDegenerate) {
      glm::mat3 holderWorld = itemWorld->matrix;
      for (flecs::entity e = holder; e != item; e = e.parent()) {
        if (const WorldTransform2D* world = e.try_get<WorldTransform2D>()) {
          holderWorld = world->matrix;
          break;
        }
      }
      return glm::vec2{glm::inverse(itemWorld->matrix) * holderWorld * glm::vec3{anchor->local, 1.0F}};
    }
  }
  if (const LayoutRect* rect = item.try_get<LayoutRect>()) {
    return rect->size * 0.5F;
  }
  if (const BoxVisual* box = item.try_get<BoxVisual>()) {
    return localCenter(*box);
  }
  if (const ImageVisual* image = item.try_get<ImageVisual>()) {
    return localCenter(*image);
  }
  return glm::vec2{0.0F};
}

void updateSnapAttachments(flecs::world& world) {
  ENGINE_ZONE_SCOPED;
  std::vector<std::pair<flecs::entity, flecs::entity>> attached;
  world.query_builder().with<SnappedTo>(flecs::Wildcard).build().each([&](flecs::entity item) {
    attached.emplace_back(item, item.target<SnappedTo>());
  });
  // An item can carry points other items are snapped to (a node with sockets snapped
  // somewhere itself): repeat while something moved, so chains settle in one frame.
  constexpr int kMaxRounds = 4;
  for (int round = 0; round < kMaxRounds; ++round) {
    bool moved = false;
    for (const auto& [item, point] : attached) {
      if (!alive(item) || !alive(point) || !item.has<Transform2D>() || item.has<BeingDragged>()) {
        continue;
      }
      const flecs::entity parent = item.parent();
      if (parent.id() != 0 && parent.has<LayoutContainer>() && isLayoutItem(item)) {
        continue;  // layout places it
      }
      const WorldTransform2D* pointWorld = point.try_get<WorldTransform2D>();
      const glm::mat3 parentMatrix = parentWorld(item);
      if (pointWorld == nullptr || std::abs(glm::determinant(parentMatrix)) < kDegenerate) {
        continue;
      }
      const Transform2D current = item.get<Transform2D>();
      const glm::vec2 inParent{glm::inverse(parentMatrix) * glm::vec3{origin(pointWorld->matrix), 1.0F}};
      const glm::vec2 position = inParent - anchorOffset(current, snapAnchorOf(item));
      if (glm::length(position - current.position) > 1e-4F) {
        item.ensure<Transform2D>().position = position;
        item.modified<Transform2D>();
        updateWorldTransforms(item, parentMatrix);
        moved = true;
      }
    }
    if (!moved) {
      break;
    }
  }
}

void warnAboutForeignSnapAnchors(flecs::world& world) {
  world.observer<const SnapAnchor>("WarnForeignSnapAnchor")
      .event(flecs::OnSet)
      .each([](flecs::entity item, const SnapAnchor& anchor) {
        if (anchor.entity.id() != 0 && !isDescendant(anchor.entity, item)) {
          std::fprintf(stderr, "ecs: SnapAnchor of entity %llu names an entity outside its subtree; its centre is used\n",
                       static_cast<unsigned long long>(item.id()));
        }
      });
}

namespace detail {

std::optional<SnapChoice> findSnap(flecs::entity root, flecs::entity item, const Draggable& draggable,
                                   glm::vec2 freePosition, const glm::mat3& parentWorld, glm::vec2 startPosition) {
  ENGINE_ZONE_SCOPED;
  if (draggable.dropKind.empty() || std::abs(glm::determinant(parentWorld)) < kDegenerate) {
    return std::nullopt;
  }
  const Transform2D current = item.get<Transform2D>();
  const glm::vec2 offset = anchorOffset(current, snapAnchorOf(item));
  const glm::mat3 toParent = glm::inverse(parentWorld);
  Search search{
      .item = item,
      .kind = draggable.dropKind,
      .anchorWorld = glm::vec2{parentWorld * glm::vec3{freePosition + offset, 1.0F}},
      .place = [&](glm::vec2 at) -> std::optional<glm::vec2> {
        const glm::vec2 position = glm::vec2{toParent * glm::vec3{at, 1.0F}} - offset;
        constexpr float kSlack = 1e-3F;
        if ((!draggable.horizontal && std::abs(position.x - startPosition.x) > kSlack) ||
            (!draggable.vertical && std::abs(position.y - startPosition.y) > kSlack) ||
            glm::any(glm::lessThan(position, draggable.min - kSlack)) ||
            glm::any(glm::greaterThan(position, draggable.max + kSlack))) {
          return std::nullopt;
        }
        return position;
      },
      .floor = std::nullopt,
      .occupied = occupants(root.world(), item),
  };
  if (const flecs::entity modal = activeModal(root); modal.is_valid()) {
    const EffectiveDrawOrder order = effectiveDrawOrder(modal);
    search.floor = std::pair{order.layer, order.stack};
  }
  std::vector<ContainerClip> clips;
  std::uint32_t sequence = 0;
  searchSubtree(root, glm::mat3{1.0F}, clips, sequence, search, {});
  return search.found ? std::optional{search.choice} : std::nullopt;
}

}  // namespace detail
}  // namespace engine
