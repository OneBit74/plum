// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>
#include <memory>
#include <utility>

#include <flecs.h>

namespace plum {

namespace detail {
struct PostedQueue;
}

/// Hands work from other threads to the UI thread. The UI (the flecs world, States,
/// bindings) belongs to one thread; a worker that has a result posts a function that
/// applies it there:
///
///     const UiPoster poster = uiPoster(world);  // on the UI thread
///     std::thread([poster, progress] {          // progress: a State<float>
///       for (int i = 1; i <= 100; ++i) {
///         work();
///         poster.post([progress, i] { progress.set(i / 100.0F); });  // runs on the UI thread
///       }
///     }).detach();
///
/// Posted functions run at the start of the next UiSystem::update (runPosted()), in the
/// order they were posted. With on-demand frames the loop may be asleep: setUiWakeup()
/// gives the poster a way to wake it (IWindow::wake()).
///
/// An exception from a posted function leaves UiSystem::update. What was posted after it stays, in
/// order, for the next update.
///
/// A poster may outlive the world, as in the detached thread above. What was posted and not run
/// is destroyed with the world, on the UI thread; what is posted later is not run.
class UiPoster {
 public:
  UiPoster() = default;
  explicit UiPoster(std::shared_ptr<detail::PostedQueue> queue) : queue_(std::move(queue)) {}

  /// Queues `action` for the UI thread and wakes it. Safe from any thread; does nothing on
  /// an empty poster and after the end of the world (`action` is then destroyed on this thread).
  void post(std::function<void()> action) const;
  [[nodiscard]] explicit operator bool() const { return queue_ != nullptr; }

 private:
  std::shared_ptr<detail::PostedQueue> queue_;
};

/// The world's poster (call on the UI thread; copy it to other threads). Requires
/// registerUiThreadComponents() (UiSystem does it).
[[nodiscard]] UiPoster uiPoster(const flecs::world& world);

/// What post() calls after queueing, from the posting thread: normally
/// `[&window] { window.wake(); }`, which makes a loop sleeping in IWindow::waitEvents()
/// draw a frame. Must be safe to call from any thread, and neither post nor call setUiWakeup().
///
/// When setUiWakeup() returns, the function set before is not running and will not be called
/// again; the end of the world does the same. So a window that `wake` uses must live until then:
/// declare the world after it, or call `setUiWakeup(world, {})` before the window goes.
void setUiWakeup(const flecs::world& world, std::function<void()> wake);

}  // namespace plum
