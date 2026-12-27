// SPDX-License-Identifier: MPL-2.0
#pragma once

// What the Inspector's parts share (dev_mode.cpp owns it): the selection, the undo stack of
// every edit, and where things are shown. The parts know this and each other as they need,
// not the Inspector.

#include <functional>
#include <optional>
#include <span>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/core/undo.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/platform/input.hpp"
#include "plum/render/renderer.hpp"
#include "selection_trail.hpp"

namespace plum::dev {

struct Nudged;  // handles.hpp

struct InspectorState {
  // --- The application's world ---
  flecs::entity appRoot{};  // its root (its world is the inspected one)
  /// As last chosen; some may be gone by now: see selection() and selectedAll().
  Selection selected{};
  /// An instance of the selected template to show in the application (chosen in the detail
  /// panel's list of them): see inApplication().
  flecs::entity pointedOut{};
  /// Selects entities as a click does: also brings the tree that lists it to the front.
  std::function<void(const Selection&)> select{};
  /// Selects an entity and leaves the panels in front as they are.
  std::function<void(flecs::entity)> selectQuietly{};
  SelectionTrail trail{};  // what was selected before (kept while the window is closed)
  /// Every edit the Inspector makes (kept while its window is closed: the shortcuts work
  /// again when it reopens).
  UndoStack history{};
  int writes{0};  // changes the Inspector made: the application is laid out again after them
  const IRenderer* renderer{nullptr};  // the application's, from the last update (measures text)

  // --- The Inspector's own world ---
  flecs::entity window{};  // the Inspector's window; invalid while it is closed

  /// The current one of the selected entities (the next one when it was deleted); invalid: none.
  [[nodiscard]] flecs::entity selection() const;
  /// All selected entities that are there, selection() the current one.
  [[nodiscard]] Selection selectedAll() const;
  /// What is outlined in the application's windows, with the handles, and moved by arrow keys
  /// there: pointedOut, else the selection.
  [[nodiscard]] flecs::entity inApplication() const;
  /// All that are outlined there.
  [[nodiscard]] Selection allInApplication() const;
  /// The Inspector window that shows `panel`: the Inspector's own, or the window its
  /// torn-off tab went into.
  [[nodiscard]] flecs::entity windowOf(flecs::entity panel) const;
};

/// An arrow key moves `entities` by a pixel, with Shift by ten; a held key is one undo step.
/// Whether it did.
bool nudgeKey(InspectorState& state, const KeyEvent& key, std::span<const Nudged> entities);

/// Draws into the surface of `window`'s OS window, then makes the surface before it current
/// again (as UiSystem::draw does). False, and nothing drawn: it has no OS window.
template <typename F>
bool drawInOsWindow(const UiSystem& ui, flecs::entity window, IRenderer& renderer, F draw) {
  const std::optional<SurfaceId> surface = ui.nativeSurface(window);
  const IWindow* os = ui.nativeWindow(window);
  if (!surface || os == nullptr) {
    return false;
  }
  const SurfaceId before = renderer.currentSurface();
  const float mainScale = renderer.contentScale();
  const glm::vec2 mainSize = glm::round(renderer.viewportSize() * mainScale);
  renderer.beginSurface(*surface, os->framebufferSize(), os->contentScale());
  draw(renderer);
  renderer.beginSurface(before, {static_cast<int>(mainSize.x), static_cast<int>(mainSize.y)}, mainScale);
  return true;
}

}  // namespace plum::dev
