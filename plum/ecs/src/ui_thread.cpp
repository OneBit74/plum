// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/ui_thread.hpp"

#include <cstddef>
#include <iterator>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"

namespace plum {

namespace detail {

// Shared between the world and every poster: the only thing other threads touch.
struct PostedQueue {
  std::mutex mutex;  // for `actions` and `closed`
  std::vector<std::function<void()>> actions;
  bool closed{false};  // the world has ended: nobody runs actions any more

  // Held while `wake` runs, so that nobody is still in it once it has been replaced: the window it
  // wakes may be destroyed then. Never taken together with `mutex`.
  std::mutex wakeMutex;
  std::function<void()> wake;
};

}  // namespace detail

namespace {

// Returns when no thread is in the old function any more.
void replaceWake(detail::PostedQueue& queue, std::function<void()> wake) {
  const std::scoped_lock lock(queue.wakeMutex);
  queue.wake.swap(wake);
}

// Actions that were taken out and not run: before what was posted meanwhile, and the loop is told.
void putBack(detail::PostedQueue& queue, std::span<std::function<void()>> actions) {
  if (actions.empty()) {
    return;
  }
  {
    const std::scoped_lock lock(queue.mutex);
    if (queue.closed) {
      return;  // the caller destroys them
    }
    queue.actions.insert(queue.actions.begin(), std::make_move_iterator(actions.begin()), std::make_move_iterator(actions.end()));
  }
  const std::scoped_lock lock(queue.wakeMutex);
  if (queue.wake) {
    queue.wake();
  }
}

// World singleton holding the queue, which posters may keep for longer than the world lives: its end
// closes it. What was not run is destroyed here, on the UI thread, as it may hold the last handle of
// an image or a font.
struct PostedActions {
  std::shared_ptr<detail::PostedQueue> queue;

  explicit PostedActions(std::shared_ptr<detail::PostedQueue> shared = nullptr) : queue(std::move(shared)) {}
  PostedActions(const PostedActions&) = delete;
  PostedActions& operator=(const PostedActions&) = delete;
  PostedActions(PostedActions&& other) noexcept = default;
  PostedActions& operator=(PostedActions&& other) noexcept {
    std::swap(queue, other.queue);
    return *this;
  }
  ~PostedActions() {
    if (!queue) {
      return;  // moved from
    }
    std::vector<std::function<void()>> dropped;
    {
      const std::scoped_lock lock(queue->mutex);
      queue->closed = true;
      dropped.swap(queue->actions);
    }
    replaceWake(*queue, {});
  }
};

}  // namespace

void UiPoster::post(std::function<void()> action) const {
  if (!queue_) {
    return;
  }
  {
    const std::scoped_lock lock(queue_->mutex);
    if (queue_->closed) {
      return;
    }
    queue_->actions.push_back(std::move(action));
  }
  const std::scoped_lock lock(queue_->wakeMutex);
  if (queue_->wake) {
    queue_->wake();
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
  replaceWake(*real.get<PostedActions>().queue, std::move(wake));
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
  std::size_t next = 0;
  try {
    while (next < actions.size()) {
      actions[next++]();
    }
  } catch (...) {
    putBack(*queue, std::span{actions}.subspan(next));  // the caller gets the exception, the next update these
    throw;
  }
}

void registerUiThreadComponents(const flecs::world& world) {
  if (!world.has<PostedActions>()) {
    world.set<PostedActions>(PostedActions{std::make_shared<detail::PostedQueue>()});
  }
}

}  // namespace plum
