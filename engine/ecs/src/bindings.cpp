#include "engine/ecs/bindings.hpp"

#include <utility>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/widgets.hpp"

namespace engine {
namespace {

// World singleton: the query over bound entities and the change count bindings last saw.
struct BindingsRegistry {
  flecs::query<const Bindings> query;
  std::uint64_t seenChanges{0};
};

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

bool updateBindings(flecs::world world) {
  ENGINE_ZONE_SCOPED;
  flecs::world real = world.get_world();
  if (!real.has<BindingsRegistry>()) {
    return false;
  }
  bool any = false;
  constexpr int kMaxRounds = 8;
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
    bool ran = false;
    for (auto& [entity, binding] : work) {
      if (entity.is_alive()) {
        ran = binding->update(entity) || ran;
      }
    }
    any = any || ran;
    if (detail::stateChangeCount.load(std::memory_order_relaxed) == before) {
      break;  // no binding changed a State: nothing else has to follow
    }
  }
  real.ensure<BindingsRegistry>().seenChanges = detail::stateChangeCount.load(std::memory_order_relaxed);
  return any;
}

bool statesChangedSinceBindings(flecs::world world) {
  flecs::world real = world.get_world();
  if (!real.has<BindingsRegistry>()) {
    return false;
  }
  return real.get<BindingsRegistry>().seenChanges != detail::stateChangeCount.load(std::memory_order_relaxed);
}

void registerBindingComponents(flecs::world& world) {
  world.component<Bindings>();
  if (!world.has<BindingsRegistry>()) {
    world.set<BindingsRegistry>({.query = world.query_builder<const Bindings>().cached().build(),
                                 .seenChanges = detail::stateChangeCount.load(std::memory_order_relaxed)});
  }
}

}  // namespace engine
