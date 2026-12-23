// SPDX-License-Identifier: MPL-2.0
#include "native_window_host.hpp"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "widgets/widget_parts.hpp"

namespace plum::detail {

void NativeWindowHost::closeGone(flecs::world& world, const Services& services, IRenderer& renderer) {
  // Surface first, then window.
  for (auto it = windows_.begin(); it != windows_.end();) {
    const flecs::entity entity = world.entity(it->first);
    if (entity.is_alive() && entity.has<NativeWindow>()) {
      ++it;
      continue;
    }
    renderer.removeSurface(it->second.surface);
    // A dialog, or the window that had the keyboard, closed: back to the main window (and
    // its focused control). macOS leaves no window key when a focused child window closes.
    const bool refocus = it->second.modal || it->second.window->isFocused();
    it = windows_.erase(it);
    if (refocus && services.main != nullptr) {
      services.main->focus();
    }
  }
}

void NativeWindowHost::open(flecs::entity entity, const Services& services, IRenderer& renderer) {
  const NativeWindow& config = entity.get<NativeWindow>();
  std::optional<glm::vec2> position = config.position;
  if (!position && services.main != nullptr) {
    // Unplaced: a little in from the main window's top-left, staggered.
    position = services.main->toScreen(glm::vec2{60.0F + (30.0F * static_cast<float>(windows_.size()))});
  }
  Window native;
  native.window = services.system->createWindow({.title = config.title,
                                                 .width = static_cast<int>(config.size.x),
                                                 .height = static_cast<int>(config.size.y),
                                                 .position = position,
                                                 .resizable = config.resizable,
                                                 .decorated = config.decorated,
                                                 .floating = config.floating,
                                                 .maximized = config.maximized,
                                                 .fullscreen = config.fullscreen,
                                                 .owner = config.ownedByMain ? services.main : nullptr});
  if (native.window == nullptr) {
    return;
  }
  native.surface = renderer.addSurface(*native.window);
  native.applied = config;
  native.scale = native.window->contentScale();
  native.input = std::make_unique<WindowInput>();
  if (services.access != nullptr) {
    native.access = services.access->forWindow(*native.window, config.title);
    native.accessTree = std::make_unique<AccessTreeSender>();
  }
  windows_.emplace(entity.id(), std::move(native));
}

// Changes from code reach the window; what the user changed reaches the component.
void NativeWindowHost::applyChanges(flecs::entity entity, Window& native) {
  // At least as large as its content needs (a torn-off tab whose page is taller than the
  // one shown when it was torn off; content that grew): the OS stops resizes below that.
  if (const LayoutRect* laid = entity.try_get<LayoutRect>(); laid != nullptr) {
    const glm::vec2 minimum = glm::ceil(laid->contentMin);
    if (minimum != native.minimum) {
      native.minimum = minimum;
      native.window->setMinimumSize(minimum);
    }
    const glm::vec2 size = entity.get<NativeWindow>().size;
    if (size.x < minimum.x || size.y < minimum.y) {
      entity.ensure<NativeWindow>().size = glm::max(size, minimum);
    }
  }
  const NativeWindow& config = entity.get<NativeWindow>();
  if (config.title != native.applied.title) {
    native.window->setTitle(config.title);
    native.applied.title = config.title;
  }
  if (config.size != native.applied.size) {
    native.window->setSize(config.size);
    native.applied.size = config.size;
  } else {
    const FramebufferSize size = native.window->framebufferSize();
    const float scale = native.window->contentScale();
    const glm::vec2 actual = glm::round(glm::vec2{static_cast<float>(size.width), static_cast<float>(size.height)} /
                                        (scale > 0.0F ? scale : 1.0F));
    // Not in the frame that sees another scale: size and scale may not belong together yet
    // (on the way to another monitor), and the user resized nothing.
    const bool rescaled = std::exchange(native.scale, scale) != scale;
    if (rescaled) {
      requestFrame(entity.world());
    } else if (size.width > 0 && actual != native.applied.size) {
      native.applied.size = actual;
      entity.ensure<NativeWindow>().size = actual;
    }
  }
  // Maximized and full screen: changed by code, the window follows; by the user, the
  // component follows.
  const auto follow = [&](bool NativeWindow::* flag, bool (IWindow::*get)() const, void (IWindow::*set)(bool)) {
    const bool wanted = entity.get<NativeWindow>().*flag;
    if (wanted != native.applied.*flag) {
      (native.window.get()->*set)(wanted);
      native.applied.*flag = wanted;
    } else if (const bool actual = (native.window.get()->*get)(); actual != native.applied.*flag) {
      native.applied.*flag = actual;
      entity.ensure<NativeWindow>().*flag = actual;
    }
  };
  follow(&NativeWindow::maximized, &IWindow::isMaximized, &IWindow::setMaximized);
  follow(&NativeWindow::fullscreen, &IWindow::isFullscreen, &IWindow::setFullscreen);
  // Moved by code: the window follows; moved by the user: `position` follows.
  if (config.position && config.position != native.applied.position) {
    native.window->setScreenPosition(*config.position);
    native.applied.position = config.position;
  } else {
    const glm::vec2 actual = native.window->screenPosition();
    if (!native.applied.position || glm::any(glm::greaterThan(glm::abs(actual - *native.applied.position), glm::vec2{0.25F}))) {
      native.applied.position = actual;
      entity.ensure<NativeWindow>().position = actual;
    }
  }
}

void NativeWindowHost::sync(flecs::world& world, const Services& services, IRenderer& renderer) {
  closeGone(world, services, renderer);
  std::vector<flecs::entity> created;
  world.each([&](flecs::entity entity, const NativeWindow&) {
    if (!windows_.contains(entity.id())) {
      created.push_back(entity);
    }
  });
  for (const flecs::entity entity : created) {
    open(entity, services, renderer);
  }
  // Before the windows' places are read back. Asked again soon while the user holds one:
  // letting go is no event everywhere.
  constexpr float kHeldSeconds = 0.25F;
  if (services.main != nullptr && mainGuard_.update(*services.main, *services.system)) {
    requestFrame(world, kHeldSeconds);
  }
  std::vector<flecs::entity> closing;
  each(world, [&](flecs::entity entity, Window& native) {
    if (native.guard.update(*native.window, *services.system)) {
      requestFrame(world, kHeldSeconds);
    }
    applyChanges(entity, native);
    if (native.window->takeCloseRequest()) {
      closing.push_back(entity);
    }
  });
  // After the loop: a handler may delete other windows.
  for (const flecs::entity entity : closing) {
    if (entity.is_alive()) {
      entity.emit<CloseRequested>({.reason = CloseReason::WindowButton});
      requestClosingDetachedTabs(entity);
    }
  }
  // The newest shown modal window blocks the others.
  modal_ = 0;
  each(world, [this](flecs::entity entity, Window& native) {
    native.modal = entity.has<Modal>() && !entity.has<Hidden>();
    if (native.modal) {
      modal_ = entity.id();
    }
  });
}

const NativeWindowHost::Window* NativeWindowHost::find(flecs::entity entity) const {
  const auto it = windows_.find(entity.id());
  return it != windows_.end() ? &it->second : nullptr;
}

bool NativeWindowHost::applyAccessRequests(const flecs::world& world) {
  bool applied = false;
  each(world, [&applied](flecs::entity entity, Window& native) {
    if (native.access != nullptr) {
      applied = applyAccessActions(entity, native.access->takeActions()) || applied;
    }
  });
  return applied;
}

void NativeWindowHost::sendAccessTrees(const flecs::world& world) {
  each(world, [](flecs::entity entity, Window& native) {
    if (native.access != nullptr && native.access->active()) {
      native.accessTree->send(entity, *native.access, native.window->contentScale(), native.input->focus.focused());
    }
  });
}

bool NativeWindowHost::accessConnected() const {
  return std::ranges::any_of(windows_, [](const auto& entry) {
    return entry.second.access != nullptr && entry.second.access->active();
  });
}

void NativeWindowHost::draw(const flecs::world& world, IRenderer& renderer) {
  if (windows_.empty()) {
    return;
  }
  // The main window is begun again with the size it had: viewport x scale.
  const SurfaceId before = renderer.currentSurface();
  const float mainScale = renderer.contentScale();
  const glm::vec2 mainSize = glm::round(renderer.viewportSize() * mainScale);
  each(world, [&renderer](flecs::entity entity, Window& native) {
    renderer.beginSurface(native.surface, native.window->framebufferSize(), native.window->contentScale());
    submitDrawables(entity, renderer);
  });
  renderer.beginSurface(before, {static_cast<int>(mainSize.x), static_cast<int>(mainSize.y)}, mainScale);
}

}  // namespace plum::detail
