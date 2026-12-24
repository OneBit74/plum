// SPDX-License-Identifier: MPL-2.0
// Internal: the OS windows of NativeWindow entities, with what each needs of its own (render
// surface, input state, screen-reader connection). UiSystem owns one.
#pragma once

#include <map>
#include <memory>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/accessibility/accessibility.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/platform/window.hpp"
#include "plum/render/renderer.hpp"

namespace plum::detail {

class NativeWindowHost {
 public:
  /// What UiSystem was given (any may be null, `system` only for closeGone()).
  struct Services {
    IWindowSystem* system{nullptr};
    IWindow* main{nullptr};
    IAccessibility* access{nullptr};
    void (*closing)(flecs::entity window){nullptr};  // after its CloseRequested (WidgetSteps)
  };
  struct Window {
    std::unique_ptr<IWindow> window;
    SurfaceId surface{kMainSurface};
    NativeWindow applied;  // what the OS window was last set to
    glm::vec2 minimum{0.0F};  // the content's minimum size, last given to the OS window
    float scale{0.0F};        // its content scale at the last sync
    ScreenGuard guard;
    std::unique_ptr<WindowInput> input;
    bool modal{false};  // had Modal at the last sync
    // Screen readers in this window (after `window`: destroyed before it).
    std::unique_ptr<IAccessibility> access;
    std::unique_ptr<AccessTreeSender> accessTree;
  };

  /// Closes the windows whose entity is gone or no longer a NativeWindow.
  void closeGone(const flecs::world& world, const Services& services, IRenderer& renderer);
  /// closeGone(), makes OS windows for new NativeWindow entities, keeps them and the main
  /// window on screen (ScreenGuard), applies changes both ways
  /// and emits close requests. Their handlers may delete windows: from then on, until the
  /// next sync(), entities here may be dead (each() passes over them).
  void sync(const flecs::world& world, const Services& services, IRenderer& renderer);

  /// Calls `visit(entity, window)` for each window whose entity is alive.
  template <typename F>
  void each(const flecs::world& world, const F& visit) {
    for (auto& [id, window] : windows_) {
      if (const flecs::entity entity = world.entity(id); entity.is_alive()) {
        visit(entity, window);
      }
    }
  }
  [[nodiscard]] const Window* find(flecs::entity entity) const;

  /// The window with Modal the others are behind (they take no input); 0: none.
  [[nodiscard]] flecs::entity_t modal() const { return modal_; }
  void focusModal() { windows_.at(modal_).window->focus(); }

  /// Applies the requests of every window's screen reader; whether there were any.
  bool applyAccessRequests(const flecs::world& world);
  void sendAccessTrees(const flecs::world& world);
  /// Whether a screen reader is connected to one of the windows.
  [[nodiscard]] bool accessConnected() const;
  /// Each window's scene into its surface; then the surface before is current again.
  void draw(const flecs::world& world, IRenderer& renderer);

 private:
  void open(flecs::entity entity, const Services& services, IRenderer& renderer);
  static void applyChanges(flecs::entity entity, Window& native, bool placed);

  std::map<flecs::entity_t, Window> windows_;  // by NativeWindow entity
  flecs::entity_t modal_{0};
  ScreenGuard mainGuard_;
};

}  // namespace plum::detail
