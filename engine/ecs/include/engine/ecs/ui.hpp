#pragma once

#include <span>
#include <vector>

#include <flecs.h>

#include "engine/accessibility/accessibility.hpp"
#include "engine/ecs/accessibility.hpp"
#include "engine/ecs/after_events.hpp"
#include "engine/ecs/bindings.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/frames.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/modal.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/ui_thread.hpp"
#include "engine/platform/clipboard.hpp"
#include "engine/platform/input.hpp"
#include "engine/platform/window.hpp"
#include "engine/render/renderer.hpp"

namespace engine {

/// What a UI frame reacts to.
struct UiInput {
  PointerState pointer{};
  std::span<const InputEvent> events{};  // valid for the call (IWindow keeps them until the next poll)
  /// A monotonic time in seconds: animations, caret blinking, smooth scrolling.
  float seconds{0.0F};
};

/// The window's pointer and the events of its last pollEvents(), at `seconds`.
[[nodiscard]] UiInput uiInput(const IWindow& window, float seconds);

/// The whole UI frame in one place: registers every UI component and runs the per-frame
/// steps in the order they depend on each other, so applications need not know it:
///
///     UiSystem ui(world, clipboard);           // once, before building entities
///     ...
///     ui.update(root, uiInput(window, seconds), renderer);  // each frame
///     ui.draw(root, renderer);
///
/// update() runs: functions posted from other threads (UiPoster), animations, bindings,
/// screen-reader requests (setAccessibility), scrolling (wheel, keys, scrollbar drags), layout of every
/// layout root under `root`, widgets, world transforms, pointer interaction, focus and
/// keyboard, text fields, the actions event handlers queued with afterEvents(), then the
/// bindings again (what the events changed: a clicked checkbox writes its State, a State
/// set in a handler updates its widgets). A layout root is a LayoutContainer whose parent is not one (or
/// that is Floating): each window, popup and free-standing panel is laid out without being
/// named. Each root is sized like updateLayout() does with the renderer's viewport as the
/// available space: by its LayoutItem (fit = its content, grow = the viewport), or the
/// whole viewport without one (a screen-filling root). makeWindow() gives windows a
/// LayoutItem, so they fit their content.
///
/// Fonts and images by path still need registerFontAssets() / registerImageAssets(),
/// which take the asset caches.
class UiSystem {
 public:
  /// Registers the scene, interaction, layout, focus, text field (with `clipboard`; null:
  /// no copy and paste), scroll, widget, animation, binding and UI-thread components.
  explicit UiSystem(flecs::world& world, IClipboard* clipboard = nullptr);

  /// One frame of UI state, before draw(). Code that reacts to the frame (reads layout
  /// rects, hover, focus) goes between update() and draw(). What event handlers change
  /// (a tab selected, a page shown, a label's text) is laid out within the same update,
  /// so draw() never shows a frame with a stale layout.
  void update(flecs::entity root, const UiInput& input, IRenderer& renderer);
  /// Submits everything under `root` (between IRenderer::beginFrame and endFrame).
  void draw(flecs::entity root, IRenderer& renderer);

  /// For on-demand frames: the seconds until the UI needs its next frame (0: right away,
  /// infinity: only on input), from what this update saw moving (see requestFrame()), or 0
  /// when a State changed after the bindings ran (code between update() and draw()).
  /// Forgets the requests. Pass it on: `app.requestFrameIn(ui.nextFrameIn(world))`.
  [[nodiscard]] static float nextFrameIn(flecs::world world);

  /// Connects screen readers (null: none). While `access` is active, update() applies
  /// its requests with the frame's input and sends the changed parts of the accessibility
  /// tree at its end; while no screen reader is connected nothing is built.
  void setAccessibility(IAccessibility* access) { access_ = access; }

  [[nodiscard]] PointerInteraction& pointer() { return pointer_; }
  [[nodiscard]] FocusManager& focus() { return focus_; }
  [[nodiscard]] ScrollInteraction& scrolling() { return scrolling_; }

 private:
  // Lays out the roots that are marked dirty or new, after comparing every laid-out
  // entity's layout inputs with its components when `detect` (detectLayoutChanges: the
  // costly part). Returns how many roots it laid out.
  int layOutChangedRoots(flecs::entity root, IRenderer& renderer, bool detect);
  // Layout, then widgets, repeated while the widgets change layout inputs (new parts and
  // labels mark their root, so the repeats need no detection); then world transforms.
  // Without `always` it does nothing when no layout input changed.
  void layOutAndPlaceWidgets(flecs::entity root, IRenderer& renderer, bool always);

  flecs::query<const LayoutContainer> containers_;
  bool primaryWasDown_{false};  // for telling whether this frame's input can have run handlers
  ContextClicks contextClicks_;
  PointerInteraction pointer_;
  FocusManager focus_;
  ScrollInteraction scrolling_;
  IAccessibility* access_{nullptr};
  AccessTreeSender accessTree_;
};

/// The layout roots under `root` (or `root` itself): LayoutContainers whose parent has no
/// LayoutContainer, or that are Floating. Hidden ones are left out.
[[nodiscard]] std::vector<flecs::entity> layoutRoots(flecs::entity root);

}  // namespace engine
