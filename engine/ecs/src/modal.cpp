#include "engine/core/profiling.hpp"
#include "engine/ecs/modal.hpp"

#include <algorithm>
#include <tuple>
#include <vector>

#include "engine/ecs/components.hpp"
#include "engine/ecs/scene.hpp"

namespace engine {
namespace {

bool visible(flecs::entity entity) {
  for (flecs::entity e = entity; e.is_valid(); e = e.parent()) {
    if (e.has<Hidden>()) {
      return false;
    }
  }
  return true;
}

bool within(flecs::entity entity, flecs::entity root) {
  for (flecs::entity e = entity; e.is_valid(); e = e.parent()) {
    if (e == root) {
      return true;
    }
  }
  return false;
}

}  // namespace

void registerModalComponents(flecs::world& world) {
  world.component<Modal>().add(flecs::With, world.component<StackingContext>());
  world.component<CloseRequested>();
}

flecs::entity activeModal(flecs::entity root) {
  if (!root.is_valid()) {
    return {};
  }
  flecs::entity best;
  EffectiveDrawOrder bestOrder{};
  root.world().each([&](flecs::entity e, const Modal&) {
    if (!visible(e) || !within(e, root)) {
      return;
    }
    const EffectiveDrawOrder order = effectiveDrawOrder(e);
    if (!best.is_valid() || std::tie(order.layer, order.stack) > std::tie(bestOrder.layer, bestOrder.stack)) {
      best = e;
      bestOrder = order;
    }
  });
  return best;
}

bool blockedByModal(flecs::entity entity, flecs::entity modal) {
  if (!modal.is_valid() || !modal.is_alive()) {
    return false;
  }
  if (!entity.is_valid() || !entity.is_alive()) {
    return true;
  }
  const EffectiveDrawOrder mine = effectiveDrawOrder(entity);
  const EffectiveDrawOrder theirs = effectiveDrawOrder(modal);
  return std::tie(mine.layer, mine.stack) < std::tie(theirs.layer, theirs.stack);
}

void updateModals(flecs::world& world) {
  ENGINE_ZONE_SCOPED;
  std::vector<flecs::entity> modals;
  world.each([&](flecs::entity e, const Modal&) {
    if (visible(e)) {
      modals.push_back(e);
    }
  });
  if (modals.empty()) {
    return;
  }
  std::uint8_t highest = 0;
  world.each([&](const DrawOrder& order) { highest = std::max(highest, order.layer); });
  for (const flecs::entity modal : modals) {
    const DrawOrder order = modal.has<DrawOrder>() ? modal.get<DrawOrder>() : DrawOrder{};
    if (order.layer < highest) {
      modal.set<DrawOrder>({.layer = highest, .z = order.z});
    }
  }
}

}  // namespace engine
