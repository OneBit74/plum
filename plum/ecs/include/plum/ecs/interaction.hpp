// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/platform/window.hpp"
#include "plum/render/box.hpp"
#include "plum/render/renderer.hpp"

namespace plum {

/// Tag: the entity reacts to the pointer (pick, hover, click) within its LayoutRect, else its
/// BoxVisual, else its ImageVisual. Without any of them its TextVisual takes the pointer
/// within the block of its lines, and its PathVisual where it is drawn: the inside of a fill,
/// whatever its color, and the stroke, gaps between dashes included and at least 6 window pixels
/// across.
struct Interactive {};
/// Tag maintained by PointerInteraction: the pointer is over this entity (topmost only).
struct Hovered {};
/// Tag maintained by PointerInteraction: the primary button went down on this entity and
/// has not been released yet.
struct Pressed {};

/// The mouse pointer's shape over this entity and what is inside it, up to a descendant with
/// one of its own; it keeps it while the entity is held, wherever the pointer goes. The
/// entity under the pointer counts, so it or something inside it has to be Interactive. A
/// Resize shape turns with the entity: it names the direction in the entity's own coordinates.
/// Text fields have PointerShape::Text without it; everything else has the arrow.
struct PointerCursor {
  PointerShape shape{PointerShape::Arrow};
};

/// State colors (InteractiveColors, Themed::interactive) follow `source`'s state instead of
/// the entity's own: a part that looks hovered or pressed while the control around it is
/// (a checkbox's box, a switch's track).
struct StateFrom {
  flecs::entity source{};
};

/// Event emitted on an entity when the primary button is pressed and released on it.
/// Subscribe with entity.observe<Click>([](Click& click) { ... }).
struct Click {
  glm::vec2 position{0.0F};  // logical pixels
  /// Set by an observer to stop the event from bubbling to the entity's ancestors.
  bool handled{false};
  /// Held at the release (Shift+click, Ctrl+click), or with the key that activated a focused
  /// entity. None for a screen reader's click.
  KeyModifiers modifiers{};
};

/// Event: the middle button was pressed and released on the entity (a Tabs' tab asks to be
/// closed on it). Bubbles like Click from the Interactive entity under the pointer; nothing
/// from behind a modal. The button changes no focus and no Pressed state.
struct MiddleClick {
  glm::vec2 position{0.0F};  // logical pixels
  bool handled{false};       // set to stop it from bubbling
};

/// Event: the user asked for a context menu: a secondary (right) button press on the entity
/// (with the Mac shortcut style also Ctrl+click, see ContextClicks), or Shift+F10 / the Menu
/// key while it has focus. Bubbles like Click from the Interactive
/// entity under the pointer, else from the window (stacking context) there, else from the
/// root (nothing from behind a modal). `position` is where to open a menu, in window
/// pixels. ContextMenu handles it; set `handled` to stop it.
struct ContextRequested {
  glm::vec2 position{0.0F};
  bool handled{false};
};

/// Emits `event` on `entity`, then on its parent, grandparent... until an observer sets
/// `event.handled` (observers receive the same object). Returns whether it was handled.
/// Used for Click, KeyInput and TextInput, so a container can react to what happens
/// inside it, like DOM event bubbling. With a valid `last` (an ancestor, e.g. the active
/// Modal) the event goes no further than it.
template <typename E>
bool bubble(flecs::entity entity, E& event, flecs::entity last = {}) {
  for (flecs::entity e = entity; e.id() != 0 && e.is_alive(); e = e.parent()) {
    e.emit<E>(event);
    if (event.handled || (last.id() != 0 && e == last)) {
      return event.handled;
    }
  }
  return false;
}

/// Event: one separate action of the user that concerns this entity or something inside it
/// (emitUserAction() delivers it to the entity and each of its ancestors). Continuous input
/// (the moves of a drag, a held key's repeats, typing into a text field) is not one each.
/// Undo stacks connected with useUndoStack() end merging at each one inside their scope.
struct UserAction {};

/// Reports a separate user action on `target` (the root for actions on the whole
/// application): emits UserAction on it and its ancestors. The engine reports pointer
/// presses (primary and secondary, on what they hit, else the root), key presses that are
/// not repeats while no text field has focus (on the focused entity, else the modal or the
/// root), gamepad buttons going down (likewise) and screen-reader actions (on their entity).
/// Report the application's own input the same way: a MIDI controller, menu commands from
/// another source.
void emitUserAction(flecs::entity target);

/// Pressing this entity and moving the pointer drags `target` (this entity when unset):
/// the target's Transform2D::position follows the pointer, converted into the target
/// parent's space (so it tracks exactly under rotated or scaled parents). Adding it adds
/// Interactive. Movement below `threshold` logical pixels is still a click; past it the
/// drag starts and the release does not click. The point grabbed on the target stays under
/// the pointer, even when the parent or the target moves, rotates or scales mid-drag (axis
/// locks and limits aside).
/// A laid-out target keeps its slot while dragged (layout leaves its position alone while
/// it has BeingDragged) and goes back into its slot afterwards.
///
/// Drag and drop: with a non-empty `dropKind`, DropTargets that accept it are hovered
/// (DropHovered, DragEnter/DragLeave) and receive a Drop on release.
struct Draggable {
  flecs::entity target{};   // what moves; invalid = this entity
  bool horizontal{true};    // allowed axes
  bool vertical{true};
  glm::vec2 min{-std::numeric_limits<float>::infinity()};  // position limits (parent space)
  glm::vec2 max{std::numeric_limits<float>::infinity()};
  float threshold{3.0F};    // logical pixels the pointer moves before a drag starts
  std::string dropKind{};   // what is dragged, for DropTarget::accepts; empty = no dropping
  bool returnUnlessDropped{false};  // back to the start position when no target took it
  /// Keeps the target's shape (its LayoutRect, else BoxVisual, else ImageVisual, else the
  /// bounds of its text or path, turned and scaled as it is) inside its parent's rect (the parent's
  /// LayoutRect, else its ClipsChildren size): the limits narrow so that the shape's upright
  /// extent stays inside, whatever the rotation. Combined with `min`/`max`; a target larger than the
  /// parent keeps its left and top edges inside. No effect without a parent rect.
  bool confine{false};
};
/// Tag maintained by PointerInteraction on the Draggable entity (the handle) while dragging.
struct Dragging {};
/// Tag maintained by PointerInteraction on the drag's target (what moves) while dragging.
struct BeingDragged {};

/// Receives drops of Draggables whose `dropKind` it accepts (`accepts` empty = any
/// non-empty kind). Hit like Interactive entities, but does not need to be one; the
/// dragged subtree is skipped.
struct DropTarget {
  std::string accepts{};
};
/// Tag maintained by PointerInteraction on the DropTarget under a droppable drag.
struct DropHovered {};

/// Events emitted on a DropTarget. `dragged` is the drag's target (what moves), `handle`
/// the Draggable entity.
struct DragEnter {
  flecs::entity dragged;
  flecs::entity handle;
};
struct DragLeave {
  flecs::entity dragged;
  flecs::entity handle;
};
struct Drop {
  flecs::entity dragged;
  flecs::entity handle;
  glm::vec2 position{0.0F};  // logical window pixels
  glm::vec2 local{0.0F};     // in the drop target's local space (origin top-left if laid out)
};

/// Receives files dropped on the window from another program (a file manager, the desktop).
/// `extensions` says which: "png", in either case, with or without the dot; empty: any file
/// and folder. Hit like DropTarget; Interactive children on it do not get in the way. A drop
/// goes to the topmost one under it that takes any of the files. Where a window (a stacking
/// context) without one covers it, or nothing is there, it goes to the nearest one around
/// that: one on the root takes what is dropped anywhere. Nothing goes past a modal. Not a
/// DropTarget, whose drags come from within the UI. There is no highlight while files are
/// held over it: the window system reports the drop only.
struct FileDropTarget {
  std::vector<std::string> extensions{};
};
/// Emitted on a FileDropTarget when files were dropped on it.
struct FilesDropped {
  std::vector<std::filesystem::path> paths;   // those it takes, at least one (show with pathText())
  std::vector<std::filesystem::path> others;  // dropped with them, but not of its extensions
  glm::vec2 position{0.0F};                   // logical window pixels
  glm::vec2 local{0.0F};                      // in the target's local space
};

/// Events emitted on the Draggable entity (the handle). Positions are the target's
/// Transform2D::position; `pointer` is in logical window pixels.
struct DragStart {
  flecs::entity target;
  glm::vec2 position{0.0F};  // where the target was when the drag began
  glm::vec2 pointer{0.0F};
};
struct DragMove {
  flecs::entity target;
  glm::vec2 position{0.0F};  // the new position (already written)
  glm::vec2 pointer{0.0F};
  flecs::entity snapPoint{};  // the SnapPoint the target sits on, if any
};
struct DragEnd {
  flecs::entity target;
  glm::vec2 position{0.0F};  // final position
  flecs::entity dropTarget{};  // the DropTarget that received a Drop, if any
  glm::vec2 pointer{0.0F};     // where the pointer was released (window pixels; may be outside the window)
  flecs::entity snapPoint{};   // the SnapPoint the target was snapped to, if any
};

/// A point that dragged items snap to: while a drag of an accepted kind (see
/// Draggable::dropKind) brings the item's anchor (SnapAnchor, else its centre) within
/// `radius` of the entity's origin, the item is placed so that its anchor sits exactly on
/// it. The item is only moved, never reparented, so the point's clipping does not apply to
/// it. Released there, the item gets (SnappedTo, point) and follows the point from then on.
/// The distance is measured in the point's own coordinates (its world transform inverted),
/// so `radius` scales with the point's parents. Points that are Hidden, clipped away by a
/// scroll container or ClipsChildren, below the active modal, inside the dragged item, or
/// full (`capacity`) do not capture. Of several in reach, the nearest (relative to its
/// radius) wins; ties go to the one drawn on top.
struct SnapPoint {
  std::string accepts{};  // the Draggable::dropKind it takes; empty = any non-empty kind
  float radius{16.0F};    // capture distance, in the point's own units
  int capacity{1};        // items snapped to it at once; 0 = no limit
};
/// The point of an item that goes onto a SnapPoint: `local` in the coordinates of `entity`,
/// a descendant of the item at any depth (the tip of a plug, laid out, turned or animated:
/// its current place counts), or in the item's own coordinates without one. An `entity`
/// outside the item's subtree cannot be brought onto a point by moving the item: the item's
/// centre is used then (and a warning logged when the component is set). Without
/// SnapAnchor: the centre of the item's LayoutRect, else of its BoxVisual, else of its
/// ImageVisual, else its origin (see snapAnchorOf()).
struct SnapAnchor {
  glm::vec2 local{0.0F};
  flecs::entity entity{};  // optional: the descendant whose point snaps
};
/// Tag maintained by PointerInteraction on the SnapPoint a drag currently snaps to (state
/// colors show it like DropHovered).
struct SnapHovered {};
/// Tag maintained by PointerInteraction while a drag lasts on what the drag carries along
/// without being part of the dragged subtree: items snapped to a point inside it (and items
/// snapped to those, and so on), and PathThrough entities running through any of them or
/// through the dragged subtree. They draw lifted like the dragged subtree (in front of its
/// siblings), so the dragged item never slides over its own wires and plugs.
struct CarriedByDrag {};
/// Relationship (SnappedTo, point) on an item released on a SnapPoint (exclusive: one point
/// per item). While it lasts, updateSnapAttachments() keeps the item's anchor on the point
/// as the point moves (scrolling, layout, a dragged parent). Remove it to let the item go;
/// starting to drag the item removes it, and deleting the point ends it.
struct SnappedTo {};

/// Events emitted on a SnapPoint. `dragged` is the item (the drag's target), `handle` the
/// Draggable entity. SnapEnter/SnapLeave: a drag starts / stops snapping to the point.
/// Snapped: the item was released on the point (before Drop and DragEnd). Unsnapped: a drag
/// took a snapped item away from the point.
struct SnapEnter {
  flecs::entity dragged;
  flecs::entity handle;
};
struct SnapLeave {
  flecs::entity dragged;
  flecs::entity handle;
};
struct Snapped {
  flecs::entity dragged;
  flecs::entity handle;
};
struct Unsnapped {
  flecs::entity dragged;
  flecs::entity handle;
};

/// The point of `item` (in its own coordinates) that snaps onto a SnapPoint: SnapAnchor
/// (a descendant's point taken into the item's coordinates through the current
/// WorldTransform2Ds), else the centre of its LayoutRect, BoxVisual or ImageVisual, else
/// its origin.
[[nodiscard]] glm::vec2 snapAnchorOf(flecs::entity item);

/// Tag: while this entity is held (pressed and not released), PointerInteraction emits
/// PointerHeld on it every frame, from the press on, so it can follow the pointer
/// (colour fields, canvases, custom sliders). Needs Interactive (or something that makes
/// it pickable) to be pressed.
struct TracksPointer {};
/// Emitted on a TracksPointer entity at the press, every frame while held, and at the
/// release (`released`). `local`: the pointer in the entity's local space.
struct PointerHeld {
  glm::vec2 position{0.0F};  // logical window pixels
  glm::vec2 local{0.0F};
  bool released{false};
  KeyModifiers modifiers{};  // held at that moment (Shift, Alt... while dragging)
};

/// Tag: the wheel over this entity is its own (zoomable canvases, views that pan): instead
/// of scrolling, ScrollInteraction emits WheelTurned on it. The innermost TakesWheel entity
/// around the topmost Interactive one under the pointer takes it, unless a ScrollContainer
/// lies in between (that one scrolls, as before) or a text field under the pointer can
/// still scroll. Needs Interactive (or something that makes it pickable).
struct TakesWheel {};
/// Emitted on a TakesWheel entity when the wheel turns over it (once per frame). Two fingers on
/// it do both: moving them turns the wheel by a step for 48 pixels, spreading them turns it
/// with Ctrl, by a step for 1.25 times the distance, around the point between them. A
/// canvas that zooms by 1.25 a step and pans by 48 pixels stays under the fingers.
struct WheelTurned {
  /// Wheel steps as PointerState::wheel: y > 0 away from the user, x > 0 right (Shift+wheel
  /// arrives as x; touchpads give fractions).
  glm::vec2 steps{0.0F};
  glm::vec2 position{0.0F};  // logical window pixels
  glm::vec2 local{0.0F};     // in the entity's local space
  /// Held at that moment: Ctrl (also for a pinch: two fingers, or a touchpad in browsers) or the platform's
  /// primary modifier usually zooms.
  KeyModifiers modifiers{};
};

/// The topmost DropTarget accepting `kind` under `point`, outside the subtree of `skip`
/// (the dragged entity), or an invalid entity. Same rules as pick().
[[nodiscard]] flecs::entity pickDropTarget(flecs::entity root, glm::vec2 point, std::string_view kind,
                                           flecs::entity skip);

/// The FileDropTarget that gets `paths` dropped at `point`, or an invalid entity.
[[nodiscard]] flecs::entity pickFileDropTarget(flecs::entity root, glm::vec2 point,
                                               std::span<const std::filesystem::path> paths);

/// The topmost entity under `point` that is Interactive or a StackingContext's own area
/// (which blocks what lies behind it), or an invalid entity.
[[nodiscard]] flecs::entity pickTopmost(flecs::entity root, glm::vec2 point);

/// The topmost Interactive, visible entity below `root` whose hit area contains `point`
/// (logical pixels), or an invalid entity. "Topmost" follows draw order: layer, stacking
/// context, z, then scene order; a stacking context's area in front of everything else at
/// the point blocks it (invalid entity). Uses WorldTransform2D from the last
/// updateWorldTransforms().
[[nodiscard]] flecs::entity pick(flecs::entity root, glm::vec2 point);

/// Where an entity draws, in its own coordinates (tools: the Inspector picks and outlines
/// any visual with it): a rectangle around `center`, `size` large, with the corners it is
/// drawn with.
struct VisualArea {
  glm::vec2 center{0.0F};
  glm::vec2 size{0.0F};
  CornerRadii radii{0.0F};
};

/// The area of whatever `entity` draws: its LayoutRect when it is laid out (containers
/// without a visual too), else its box, image, gradient or border; a text by its lines
/// (needs `renderer` for the font: nullopt without it), a path by the bounds of its
/// control points (strokes widen it; picking tests the path itself). nullopt for an entity that draws nothing measurable.
[[nodiscard]] std::optional<VisualArea> visualArea(flecs::entity entity, const IRenderer* renderer = nullptr);

/// The upright window-pixel rectangle around what `entity` and its subtree draw: the union
/// of their visualArea()s through their world transforms, with what a clipping entity
/// (scroll container, ClipsChildren) holds counted as its clip rectangle. Hidden subtrees
/// are left out, and so are shadows. nullopt when nothing in it draws anything measurable.
/// For placing (the Inspector's render view fits it into its panel), not for input.
[[nodiscard]] std::optional<ClipRect> drawnBounds(flecs::entity entity, const IRenderer* renderer = nullptr);

/// The topmost entity drawn at `point` (logical pixels) below `root`: like pick() (draw
/// order, stacking contexts, scroll clips, each entity's own turned and scaled
/// coordinates), but every entity with a visualArea() counts (a path where it is drawn), Interactive or not, and
/// what lies behind a modal too. For tools (the Inspector's select mode); invalid when
/// nothing is drawn there.
[[nodiscard]] flecs::entity pickVisual(flecs::entity root, glm::vec2 point, const IRenderer* renderer = nullptr);

/// The pointer's shape over `entity`: that of the nearest PointerCursor on it or around it (a
/// text field without one: Text), up to the window it is in. Arrow without one and for an
/// invalid entity.
[[nodiscard]] PointerShape pointerShapeOf(flecs::entity entity);

/// The Mac convention that Ctrl+click is a right click. With ShortcutStyle::Mac, filter()
/// turns primary presses made with Ctrl held into secondaryPresses (context requests) and
/// removes them, their releases and the held button from the state, so nothing else (clicks,
/// drags, scrollbars, text fields) sees them. Other styles pass the state through. Keeps
/// whether such a press is still held between frames; UiSystem::update() applies it first.
class ContextClicks {
 public:
  [[nodiscard]] PointerState filter(const PointerState& pointer, ShortcutStyle style);

 private:
  bool rawDown_{false};  // the unfiltered button, for buttonTransitions()
  bool held_{false};     // a Ctrl+click press is held
};

/// Decides what a finger does (PointerState::touch); other pointers pass through.
/// - A tap (lifted within 8 px) is a press and a release at once, when it lifts.
/// - Moved, it scrolls the innermost ScrollContainer (or multi-line TextField) under it that
///   can move that way, by as much as it moves; let go while moving, the content glides on.
///   Nothing is pressed then. A finger that stops such a glide does not click.
/// - It drags like a mouse where nothing scrolls that way, after resting for 0.35 s, and at once
///   on what follows the pointer itself: TracksPointer, TakesWheel, a scrollbar's thumb.
/// - Resting for 0.35 s on anything but what follows the pointer, it first asks for a context menu
///   (secondaryPresses, so ContextRequested). If something handles that, the finger does
///   nothing more, and a press it made is cancelled; else it goes on as above.
/// - A second finger (PointerState::secondFinger) ends all that without a click; the two zoom
///   (PointerState::pinch) and pan (its wheel) what is between them. When one lifts, the other does
///   nothing more.
/// After it left nothing is hovered. UiSystem::update() applies it before everything else that
/// takes the pointer.
class TouchInteraction {
 public:
  /// `seconds`: a monotonic time; NaN: no resting and no gliding. Scrolls, and returns the
  /// pointer for the rest of the frame.
  [[nodiscard]] PointerState filter(flecs::entity root, const PointerState& pointer, double seconds);

  /// Whether the primary button (or the finger) was down in the last update, whatever became of it.
  [[nodiscard]] bool down() const { return rawDown_; }
  /// Whether the context menu this asked for was opened (PointerInteraction::contextHandled()), to
  /// be told in the same frame. Without an answer it was not.
  void contextAnswered(bool opened);
  /// Whether the finger that is down does nothing more: it opened a menu, or pinched.
  [[nodiscard]] bool spent() const { return finger_ == Finger::Pinches || finger_ == Finger::Spent; }

  /// Whether a finger scrolls now, or what it scrolled still glides.
  [[nodiscard]] bool scrolling() const { return finger_ == Finger::Scrolls || glider_.id() != 0; }

 private:
  enum class Finger : std::uint8_t {
    Up,
    Undecided,  // it may be a tap
    Drags,
    Scrolls,
    Pinches,  // with a second one
    Spent,    // nothing more until it lifts
  };
  enum class Menu : std::uint8_t {
    Never,  // of this finger, or no more
    Ask,    // once it rested long enough
    Asked,  // in the last frame
  };
  struct Sample {
    glm::vec2 position;
    double seconds;
  };
  void begin(flecs::entity root, glm::vec2 at, double seconds);
  void decide(glm::vec2 at);
  void follow(glm::vec2 at, double seconds);
  void letGo(double seconds);
  void pinch(PointerState& out, glm::vec2 a, glm::vec2 b);
  void glide(flecs::entity root, double seconds);

  bool rawDown_{false};  // the unfiltered button, for buttonTransitions()
  Finger finger_{Finger::Up};
  bool caught_{false};  // it stopped a glide
  Menu menu_{Menu::Never};
  bool cancel_{false};  // the press it made ends in the next frame
  glm::vec2 start_{0.0F};
  double startSeconds_{0.0};
  flecs::entity pressed_;                  // what is under its start
  bool dragsX_{false};                     // which goes with it at once, in its own coordinates
  bool dragsY_{false};
  std::vector<flecs::entity> scrollers_;   // around its start, innermost first
  flecs::entity target_;                   // the one it scrolls
  glm::vec2 last_{0.0F};                   // where it scrolled or dragged to
  float apart_{0.0F};                      // two fingers: how far, and the point between them, as of
  glm::vec2 middle_{0.0F};                 // what they did so far
  bool zooms_{false};
  bool pans_{false};
  std::vector<Sample> samples_;            // for its speed
  flecs::entity glider_;                   // what goes on by itself, at `velocity_` px/s
  glm::vec2 velocity_{0.0F};
  double glideSeconds_{0.0};
};

/// World singleton written by PointerInteraction::update(): where the pointer was, in window
/// pixels, and whether it was over the window. Code that runs before the pointer update in
/// a frame (widgets) reads the last frame's, consistent with the Hovered tag it sees.
struct PointerPosition {
  glm::vec2 position{0.0F};
  bool inside{false};
  /// The root of the window the position is in (several windows: the one the pointer is
  /// over, else the last one it was over).
  flecs::entity_t window{0};
};

/// Turns per-frame pointer samples into Hovered/Pressed tags and Click events. Keeps the
/// entities it touched between frames; deleted entities are handled.
class PointerInteraction {
 public:
  /// Call once per frame after updateWorldTransforms(), before drawing. Button changes are
  /// replayed in order at their own positions (PointerState::buttonEvents), so a click
  /// shorter than a frame still clicks, and presses and releases act where they happened.
  void update(flecs::entity root, const PointerState& pointer);
  /// Whether something handled a ContextRequested of the last update's secondary presses.
  [[nodiscard]] bool contextHandled() const { return contextHandled_; }

  [[nodiscard]] flecs::entity hovered() const { return hovered_; }
  /// What the primary button holds, or an invalid entity.
  [[nodiscard]] flecs::entity pressed() const { return pressed_; }
  /// Whether the primary button went down in the last update(), and on what (an invalid
  /// entity when it went down over nothing interactive).
  [[nodiscard]] bool pressedThisFrame() const { return pressedThisFrame_; }
  [[nodiscard]] flecs::entity pressTarget() const { return pressTarget_; }
  /// The topmost entity under the last press, including a window's blocking area (see
  /// pickTopmost()); pressTarget() is only Interactive entities.
  [[nodiscard]] flecs::entity pressTopmost() const { return pressTopmost_; }
  /// Where it was, in window pixels.
  [[nodiscard]] glm::vec2 pressPosition() const { return pressPosition_; }
  /// The Draggable entity being dragged (past its threshold), or an invalid entity.
  [[nodiscard]] flecs::entity dragging() const { return dragActive_ ? dragHandle_ : flecs::entity{}; }

 private:
  static void dropFiles(flecs::entity root, const FileDrop& drop);
  void press(flecs::entity root, glm::vec2 at);
  void release(flecs::entity root, const PointerButtonEvent& event);
  void updateDrag(glm::vec2 pointer);
  void endDrag(flecs::entity dropTarget = {}, flecs::entity snapPoint = {});
  void setDropHover(flecs::entity target);
  void setSnapHover(flecs::entity point);

  // Drag candidate from the press until release; active once past the threshold.
  flecs::entity dragHandle_;
  flecs::entity dragTarget_;
  bool dragActive_{false};
  glm::vec2 dragPressPointer_{0.0F};
  glm::vec2 dragPointer_{0.0F};  // the pointer at the last drag update
  glm::vec2 dragStartPosition_{0.0F};
  // The grabbed point in the target's own (local) space: kept under the pointer, so
  // drags stay exact while the parent or the target itself moves, rotates or scales.
  glm::vec2 dragGrabLocal_{0.0F};
  flecs::entity dropHover_;
  flecs::entity snapHover_;  // the SnapPoint the drag snaps to
  std::vector<flecs::entity> carried_;  // CarriedByDrag entities of this drag
  void liftCarried();
  void dropCarried();
  flecs::entity root_;
  flecs::entity tracking_;  // a held TracksPointer entity
  void emitHeld(glm::vec2 at, bool released);
  KeyModifiers modifiers_{};  // held during this frame's pointer update

  flecs::entity hovered_;
  flecs::entity middlePressed_;  // what the middle button went down on
  flecs::entity pressTarget_;
  flecs::entity pressTopmost_;
  glm::vec2 pressPosition_{0.0F};
  bool pressedThisFrame_{false};
  bool contextHandled_{false};
  flecs::entity pressed_;
  bool wasDown_{false};
};

}  // namespace plum
