// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/ui_thread.hpp"

#include <mutex>
#include <utility>
#include <vector>

#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"

namespace plum {

namespace detail {

// Shared between the world and every poster: the only thing other threads touch.
struct PostedQueue {
  std::mutex mutex;
  std::vector<std::function<void()>> actions;
  std::function<void()> wake;
};

}  // namespace detail

namespace {

// World singleton holding the queue.
struct PostedActions {
  std::shared_ptr<detail::PostedQueue> queue;
};

}  // namespace

void UiPoster::post(std::function<void()> action) const {
  if (!queue_) {
    return;
  }
  std::function<void()> wake;
  {
    const std::scoped_lock lock(queue_->mutex);
    queue_->actions.push_back(std::move(action));
    wake = queue_->wake;
  }
  if (wake) {
    wake();
  }
}

UiPoster uiPoster(const flecs::world& world) {
  flecs::world real = world.get_world();
  return real.has<PostedActions>() ? UiPoster{real.get<PostedActions>().queue} : UiPoster{};
}

void setUiWakeup(const flecs::world& world, std::function<void()> wake) {
  flecs::world real = world.get_world();
  if (!real.has<PostedActions>()) {
    return;
  }
  detail::PostedQueue& queue = *real.get<PostedActions>().queue;
  const std::scoped_lock lock(queue.mutex);
  queue.wake = std::move(wake);
}

void runPosted(const flecs::world& world) {
  PLUM_ZONE_SCOPED;
  flecs::world real = world.get_world();
  if (!real.has<PostedActions>()) {
    return;
  }
  const std::shared_ptr<detail::PostedQueue> queue = real.get<PostedActions>().queue;
  std::vector<std::function<void()>> actions;
  {
    const std::scoped_lock lock(queue->mutex);
    actions.swap(queue->actions);
  }
  for (std::function<void()>& action : actions) {
    action();
  }
}

void registerUiThreadComponents(const flecs::world& world) {
  if (!world.has<PostedActions>()) {
    world.set<PostedActions>({std::make_shared<detail::PostedQueue>()});
  }
}

}  // namespace plum
