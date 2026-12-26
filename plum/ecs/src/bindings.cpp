// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/bindings.hpp"

#include <algorithm>
#include <atomic>
#include <optional>
#include <ranges>
#include <unordered_set>
#include <utility>

#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/layout.hpp"
#include "focus_search.hpp"

namespace plum {
namespace {

// World singleton: the query over bound entities and the change count bindings last saw.
struct BindingsRegistry {
  flecs::query<const Bindings> query;
  std::uint64_t seenChanges{0};
};

// Counts bindings ever created: a round that created some (rows made by bindEach bring
// their own) is followed by another, so the new ones run in the same update.
std::atomic<std::uint64_t> bindingsCreated{0};

// Bindings that keep changing each other stop after as many.
constexpr int kMaxRounds = 8;

}  // namespace

namespace detail {

bool ComputedBinding::update(flecs::entity entity) {
  if (ran_ && readsCurrent(reads_)) {
    return false;
  }
  std::vector<StateRead> reads;
  {
    const StateReadScope scope(reads);
    fn_(entity);
  }
  reads_ = std::move(reads);
  ran_ = true;
  return true;
}

void addBinding(flecs::entity entity, std::shared_ptr<Binding> binding) {
  entity.ensure<Bindings>().list.push_back(std::move(binding));
  entity.modified<Bindings>();
  bindingsCreated.fetch_add(1, std::memory_order_relaxed);
}

namespace {

void collectBindings(flecs::entity entity, std::vector<std::pair<flecs::entity, std::shared_ptr<Binding>>>& into) {
  if (const Bindings* bound = entity.try_get<Bindings>()) {
    for (const std::shared_ptr<Binding>& binding : bound->list) {
      into.emplace_back(entity, binding);
    }
  }
  entity.children([&](flecs::entity child) { collectBindings(child, into); });
}

}  // namespace

void runBindingsIn(flecs::entity entity) {
  for (int round = 0; round < kMaxRounds && entity.is_alive(); ++round) {
    std::vector<std::pair<flecs::entity, std::shared_ptr<Binding>>> work;
    collectBindings(entity, work);
    const std::uint64_t before = stateChangeCount.load(std::memory_order_relaxed);
    const std::uint64_t created = bindingsCreated.load(std::memory_order_relaxed);
    for (auto& [bound, binding] : work) {
      if (bound.is_alive()) {
        binding->update(bound);
      }
    }
    if (stateChangeCount.load(std::memory_order_relaxed) == before &&
        bindingsCreated.load(std::memory_order_relaxed) == created) {
      return;
    }
  }
}

void moveFocusToNextRow(flecs::entity container, std::span<const flecs::entity> before, std::span<const flecs::entity> removed) {
  if (removed.empty() || !container.has<FocusMovesToNextRow>()) {
    return;
  }
  const std::optional<FocusInRow> focus = focusInRows(container);
  if (!focus || !std::ranges::contains(removed, focus->row)) {
    return;
  }
  std::unordered_set<flecs::entity_t> gone;
  for (const flecs::entity row : removed) {
    gone.insert(row.id());
  }
  const auto takesFocus = [&](flecs::entity row) {
    return row.is_alive() && !gone.contains(row.id()) && requestFocusInRow(row, focus->place).is_valid();
  };
  const auto at = std::ranges::find(before, focus->row);
  if (std::any_of(at, before.end(), takesFocus)) {
    return;
  }
  for (const flecs::entity row : std::ranges::subrange(before.begin(), at) | std::views::reverse) {
    if (takesFocus(row)) {
      return;
    }
  }
}

void placeRows(flecs::entity container, std::span<const flecs::entity> rows, std::span<const flecs::entity> removed) {
  std::unordered_set<flecs::entity_t> listed;
  for (const flecs::entity row : rows) {
    listed.insert(row.id());
  }
  std::unordered_set<flecs::entity_t> gone;
  for (const flecs::entity row : removed) {
    gone.insert(row.id());
  }
  // The rows go where the first of the old or new rows was; other children keep their places.
  std::vector<flecs::entity_t> order;
  bool placed = false;
  container.children([&](flecs::entity child) {
    const bool row = listed.contains(child.id());
    if (row || gone.contains(child.id())) {
      if (!placed) {
        for (const flecs::entity r : rows) {
          order.push_back(r.id());
        }
        placed = true;
      }
      return;
    }
    order.push_back(child.id());
  });
  if (!placed) {
    for (const flecs::entity r : rows) {
      order.push_back(r.id());
    }
  }
  for (const flecs::entity row : removed) {
    row.destruct();
  }
  std::vector<flecs::entity_t> current;
  container.children([&](flecs::entity child) { current.push_back(child.id()); });
  if (current == order) {
    return;
  }
  if (!container.has(flecs::OrderedChildren)) {
    container.add(flecs::OrderedChildren);
  }
  const flecs::world world = container.world().get_world();
  ecs_set_child_order(world.c_ptr(), container.id(), order.data(), static_cast<std::int32_t>(order.size()));
  markLayoutDirty(container);  // a new order: no event tells layout
}

}  // namespace detail

void effect(flecs::entity entity, std::function<void(flecs::entity)> fn) {
  detail::addBinding(entity, std::make_shared<detail::ComputedBinding>(std::move(fn)));
}

void bindText(flecs::entity entity, std::function<std::string()> text) {
  effect(entity, [text = std::move(text)](flecs::entity e) {
    flecs::entity target = e;
    if (const Button* button = e.try_get<Button>(); button != nullptr && button->label.is_valid()) {
      target = button->label;
    }
    std::string value = text();
    if (!target.is_alive()) {
      return;
    }
    const TextVisual* visual = target.try_get<TextVisual>();
    if (visual != nullptr && visual->text == value) {
      return;
    }
    target.ensure<TextVisual>().text = std::move(value);
    target.modified<TextVisual>();
  });
}

void bindShown(flecs::entity entity, std::function<bool()> shown) {
  effect(entity, [shown = std::move(shown)](flecs::entity e) {
    const bool show = shown();
    if (show == e.has<Hidden>()) {
      show ? e.remove<Hidden>() : e.add<Hidden>();
    }
  });
}

bool updateBindings(const flecs::world& world) {
  PLUM_ZONE_SCOPED;
  flecs::world real = world.get_world();
  if (!real.has<BindingsRegistry>()) {
    return false;
  }
  bool any = false;
  for (int round = 0; round < kMaxRounds; ++round) {
    // Collected first: bindings may add or remove components (Hidden, a new TextVisual),
    // delete entities or create bindings. The shared pointers keep each binding alive
    // while it runs, even when its entity goes.
    std::vector<std::pair<flecs::entity, std::shared_ptr<detail::Binding>>> work;
    real.get<BindingsRegistry>().query.each([&](flecs::entity e, const Bindings& bindings) {
      for (const std::shared_ptr<detail::Binding>& binding : bindings.list) {
        work.emplace_back(e, binding);
      }
    });
    const std::uint64_t before = detail::stateChangeCount.load(std::memory_order_relaxed);
    const std::uint64_t created = bindingsCreated.load(std::memory_order_relaxed);
    bool ran = false;
    for (auto& [entity, binding] : work) {
      if (entity.is_alive()) {
        ran = binding->update(entity) || ran;
      }
    }
    any = any || ran;
    if (detail::stateChangeCount.load(std::memory_order_relaxed) == before &&
        bindingsCreated.load(std::memory_order_relaxed) == created) {
      break;  // no binding changed a State or made new bindings: nothing else has to follow
    }
  }
  real.ensure<BindingsRegistry>().seenChanges = detail::stateChangeCount.load(std::memory_order_relaxed);
  return any;
}

bool statesChangedSinceBindings(const flecs::world& world) {
  flecs::world real = world.get_world();
  if (!real.has<BindingsRegistry>()) {
    return false;
  }
  return real.get<BindingsRegistry>().seenChanges != detail::stateChangeCount.load(std::memory_order_relaxed);
}

void registerBindingComponents(const flecs::world& world) {
  world.component<Bindings>();
  if (!world.has<BindingsRegistry>()) {
    world.set<BindingsRegistry>({.query = world.query_builder<const Bindings>().cached().build(),
                                 .seenChanges = detail::stateChangeCount.load(std::memory_order_relaxed)});
  }
}

}  // namespace plum
