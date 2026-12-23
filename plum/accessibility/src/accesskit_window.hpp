// SPDX-License-Identifier: MPL-2.0
#pragma once

// What AccessKit's adapters for the different systems have in common: one connection per
// window, whose tree is sent by the UI thread and whose handlers AccessKit calls.

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <accesskit.h>

#include "accesskit_nodes.hpp"
#include "plum/accessibility/accessibility.hpp"
#include "plum/platform/window.hpp"

namespace plum::detail {

/// AccessKit calls the handlers from any thread (on Linux always from one of its own), also
/// while the UI thread is in update(), and some even after the adapter was freed. So they
/// get a number (handlerData()) instead of a pointer, find what they need in `Shared` by it,
/// and nothing once the connection is gone. They ask the window for nothing but wake().
///
/// A system's class makes its adapter with the three handlers and frees it in its destructor.
class AccessKitWindow : public IAccessibility {
 public:
  ~AccessKitWindow() override;
  AccessKitWindow(const AccessKitWindow&) = delete;
  AccessKitWindow& operator=(const AccessKitWindow&) = delete;
  AccessKitWindow(AccessKitWindow&&) = delete;
  AccessKitWindow& operator=(AccessKitWindow&&) = delete;

  [[nodiscard]] bool active() const final { return shared_->active; }
  [[nodiscard]] std::uint64_t activations() const final { return shared_->activations; }
  void update(const AccessTreeUpdate& changes) final;
  [[nodiscard]] std::vector<AccessActionRequest> takeActions() final;

 protected:
  AccessKitWindow(IWindow* window, std::string title);

  [[nodiscard]] const IWindow& host() const { return *window_; }
  [[nodiscard]] void* handlerData() const;

  // AccessKit's handlers.
  static accesskit_tree_update* activate(void* data);
  static void act(accesskit_action_request* request, void* data);
  static void deactivate(void* data);

  /// Every frame while active: the window's focus and place, where the adapter wants them.
  virtual void tellWindowState() {}
  /// The adapter's update_if_active.
  virtual void push(accesskit_tree_update_factory make, void* data) = 0;

 private:
  struct Shared {
    explicit Shared(IWindow* w, std::string name) : window(w), title(std::move(name)) {}

    std::atomic<bool> active{false};
    std::atomic<std::uint64_t> activations{0};
    std::mutex mutex;  // for the rest
    IWindow* window;   // null once the connection is gone
    std::string title;
    float scale{1.0F};  // as of the last frame
    std::vector<AccessActionRequest> actions;
  };
  static std::shared_ptr<Shared> find(void* data);
  static accesskit_tree_update* factory(void* data);

  IWindow* window_;
  std::string title_;
  std::uintptr_t number_;
  std::shared_ptr<Shared> shared_;
  // What AccessKit has, since the activation `seen_`.
  std::uint64_t seen_{0};
  std::uint64_t sentFocus_{kAccessWindowNode};
  SentTexts sentTexts_;
  const AccessTreeUpdate* pending_{nullptr};
};

}  // namespace plum::detail
