// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cmath>
#include <limits>
#include <optional>
#include <span>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/render/clip_rect.hpp"

#include "plum/platform/input.hpp"
#include "plum/platform/window.hpp"

namespace plum {

/// Makes a LayoutContainer scroll: its children are shifted by `offset`, and everything inside is
/// clipped to the container's rectangle. Children that can shrink do so first, down to their
/// minimum (LayoutItem::shrink = 0 keeps their full size).
/// Give the container a fixed or grow size along the scrolling axes (a fit size would
/// simply grow to the content). Scrolled by the wheel (Shift+wheel: sideways), by dragging
/// or clicking its scrollbars, by keys while focus is inside it, while dragging past its
/// edges, and when focus moves to something out of view (see ScrollInteraction).
/// Adding it creates one ScrollbarTrack child per axis (see there).
struct ScrollContainer {
  bool vertical{true};
  bool horizontal{false};
  float wheelStep{48.0F};  // pixels per wheel step and per arrow key press
  bool showScrollbars{true};  // also makes the bars draggable
  std::optional<glm::vec4> scrollbarColor{};  // unset: the theme's Scrollbar color
  bool smooth{true};  // ease towards new offsets (needs `seconds` in ScrollInteraction::update)
};

/// Where a ScrollContainer is scrolled to. Added with the ScrollContainer, so it survives
/// `set<ScrollContainer>(...)`. Set `offset` to jump; the rest is kept by layout and
/// ScrollInteraction.
struct ScrollState {
  glm::vec2 offset{0.0F};    // how far the content is scrolled (>= 0); set it to jump
  glm::vec2 content{0.0F};   // size of the laid-out content, padding included
  glm::vec2 viewport{0.0F};  // size of the container
  glm::vec2 target{0.0F};    // where a smooth scroll is heading (valid while `animating`)
  bool animating{false};
  glm::bvec2 barActive{false};  // bar hovered or dragged: drawn wider

  [[nodiscard]] glm::vec2 maxOffset() const { return glm::max(content - viewport, glm::vec2{0.0F}); }
  /// Where the content is heading: the animation target, else the current offset.
  [[nodiscard]] glm::vec2 destination() const { return animating ? target : offset; }
};

/// An invisible, Interactive strip along one edge of a scroll container (12 px, the
/// container's layer, drawn above its content), created automatically as a child of each
/// ScrollContainer and placed by layout; Hidden while that axis has nothing to scroll.
/// Pressing it drags the thumb or pages towards the pointer; it takes the press, so the
/// content below is not clicked, and pressing it does not change focus.
struct ScrollbarTrack {
  int axis{1};  // 0 = horizontal bar (x), 1 = vertical bar (y)
};

/// Tag: the entity is to be scrolled into view (see scrollIntoView()); removed once done.
struct ScrollIntoView {};

/// Scrolls every scroll container around `entity` so that it is in view, as focus does
/// when it moves (smoothly where the container scrolls smoothly): at the start of the next
/// update, once the entity is laid out, so an entity made or moved this frame works too.
/// For selections made from code (a list or tree row) and search results. The request
/// waits while the entity has no layout yet and goes when it is deleted.
void scrollIntoView(flecs::entity entity);

/// Pointer and keyboard scrolling. Call once per frame before updateLayout(), so the new
/// offsets show in the same frame (hit tests use the previous frame's transforms).
class ScrollInteraction {
 public:
  /// - The wheel scrolls the innermost container under the pointer that can still move in
  ///   that direction (scroll chaining).
  /// - Scrollbars: dragging the thumb scrolls immediately; pressing the track beside the
  ///   thumb pages towards the pointer.
  /// - Keys (`events`; press and repeat): arrows by `wheelStep`, up to four times that the
  ///   longer one is held (with `seconds`), PageUp/PageDown by most
  ///   of the viewport, Home/End to the ends, in the innermost container around the
  ///   focused entity that can move (or under the pointer when nothing is focused).
  ///   Ignored while a text field (AcceptsText) has focus; the arrows also with
  ///   FocusNavigation::arrowKeys, where the FocusManager scrolls if it has nowhere to go.
  /// - While something inside a container is dragged (Dragging) or drag-selected (a
  ///   TextField), the pointer past the container's edge scrolls it, faster the further.
  /// - When `focused` changed since the last call, the containers around it scroll just
  ///   enough to show it.
  /// `seconds` is a monotonic time; it drives smooth scrolling and auto-scroll speed. NaN
  /// (the default) turns smoothing off: new offsets apply at once.
  void update(flecs::entity root, const PointerState& pointer, flecs::entity focused,
              std::span<const InputEvent> events = {},
              double seconds = std::numeric_limits<double>::quiet_NaN());

  /// The container whose scrollbar thumb is being dragged, or an invalid entity.
  [[nodiscard]] flecs::entity draggingBar() const { return barContainer_; }

 private:
  flecs::entity lastFocused_;
  bool wasDown_{false};
  flecs::entity pressTarget_;   // what the last press hit (for auto-scroll)
  flecs::entity barContainer_;  // thumb drag in progress
  int barAxis_{1};
  float barGrab_{0.0F};         // pointer - thumb start along the axis, at the press
  float barAt_{std::numeric_limits<float>::quiet_NaN()};  // the pointer along the axis, as of the last update
  // How much further than one step an arrow key goes that has been held (repeats).
  float heldFactor(const KeyEvent& key, double seconds);

  Key heldKey_{Key::Unknown};   // the arrow key being held, and since when
  double heldSince_{0.0};
  double lastSeconds_{std::numeric_limits<double>::quiet_NaN()};
};

namespace detail {
/// Tag on a pressed entity that drags something by itself (a tree's row, without
/// Draggable): the containers around it scroll at their edges as for Dragging.
struct ScrollsAtEdges {};

/// On an entity with a drag of its own: the ways a finger moving on it (in its own coordinates)
/// drags it at once; the other ways scroll what is around it, unless the finger rested first.
/// Without it: both for TracksPointer, neither for anything else (see TouchInteraction).
struct FingerDrags {
  bool horizontal{true};
  bool vertical{true};

  friend bool operator==(const FingerDrags&, const FingerDrags&) = default;
};

/// On a widget that uses some of the scrolling keys itself: while the focus is in it, the
/// containers around it do not scroll by those too. As it stands, a widget with rows (a
/// ListView, which scrolls to where it goes). A control with a value has Adjustable instead.
struct TakesScrollKeys {
  bool upDown{true};
  bool leftRight{false};
  bool others{true};  // PageUp, PageDown, Home, End

  friend bool operator==(const TakesScrollKeys&, const TakesScrollKeys&) = default;
};

/// Tag on a container that scrolls sideways along with another one (a table's header, with its
/// rows): a plain wheel does not turn it, and inside it Left, Right, Home and End belong to the
/// widget.
struct FollowsScroll {};

/// On a scroll container with items that stay at its left edge (PartLayout::pinned, of itself or
/// its rows): the width they take. What is tagged SlidesUnder in it shows, and can be hit, only
/// beside that, and is scrolled into view there.
struct PinnedArea {
  float width{0.0F};
};
/// Tag on what scrolls beside the pinned items of a PinnedArea: an item of the container or of a
/// row in it, with nothing that clips between.
struct SlidesUnder {};

/// Scrolls a container by `steps` of its wheelStep (x > 0: right, y > 0: down), smoothly where
/// it does. Returns whether it could go that way.
bool scrollBySteps(flecs::entity container, glm::vec2 steps);
/// ... by `pages`, as PageUp and PageDown do: a little less than what is shown.
bool scrollByPages(flecs::entity container, glm::vec2 pages);
/// ... to `offset`, as far as it goes; along the axes it scrolls.
bool scrollToOffset(flecs::entity container, glm::vec2 offset);

/// Places, sizes and shows/hides a container's ScrollbarTrack children (called by layout).
void placeScrollbarTracks(flecs::entity container, const ScrollContainer& scroll, const ScrollState& state);
}  // namespace detail

/// The clip that applies to `entity`'s visuals: the intersection of the rectangles of all
/// scroll containers above it (the same clip submitDrawables uses), or nullopt if none.
/// For overlays drawn outside the scene pass, such as focus rings. Uses the last
/// updateWorldTransforms() and updateLayout().
[[nodiscard]] std::optional<ClipRect> visibleClip(flecs::entity entity);

/// The thumb of a container's scrollbar along `axis` (0 = x, 1 = y) in the container's
/// local space: (left, top, width, height). Zero size when the content fits. Wider while
/// `barActive` (hovered or dragged).
[[nodiscard]] glm::vec4 scrollbarThumb(const ScrollContainer& scroll, const ScrollState& state, int axis);

}  // namespace plum
