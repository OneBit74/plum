// SPDX-License-Identifier: MPL-2.0
#pragma once

// The Inspector's selection overlay and its handles (design note, part H; decision D10): the
// selected entity is outlined in the application's window that shows it, with handles that
// move, scale, resize and turn it. Like the hover outline (select_mode.hpp) it is a small
// scene in the Inspector's world, drawn over the application on the dev layer, so no pick,
// focus, screen reader or persistence of the application ever sees it. Handle hit tests map
// the pointer into each handle's own (turned) coordinates.

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/core/undo.hpp"
#include "plum/dev/dev_mode.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/platform/input.hpp"
#include "plum/platform/window.hpp"
#include "plum/render/renderer.hpp"

namespace plum::dev {

/// What the handles may do to an entity (D10).
struct HandleRules {
  bool move{false};    // free: not placed by its parent's LayoutContainer, not a window
  bool turn{false};    // turn, scale and resize: an entity with a Transform2D, not a window
  /// It has a layout size (LayoutRect) or is an image: the size handles resize it (Alt: scale).
  bool resize{false};
  /// The axes a resize changes: those whose LayoutItem rule is a size (fixed pixels or a
  /// percent), and those in `image`. Other fit and grow axes are never changed: resizing
  /// would have to change the rule's kind, which is left to the user (the detail panel).
  glm::bvec2 resizable{false};
  /// The axes on which ImageVisual::size is what a resize changes: both of an image no layout
  /// sizes, and a laid-out image's fit axes, unless its container stretches it there.
  glm::bvec2 image{false};
};

/// The rules for `entity` of the application's world: windows (the application's root,
/// native windows, in-page windows' roots) only get the outline.
[[nodiscard]] HandleRules handleRules(flecs::entity entity, flecs::entity appRoot);

class SelectionOverlay {
 public:
  SelectionOverlay(const flecs::world& world, float textSize);

  /// Outlines `target` with its handles (invalid: nothing). Call after the application's
  /// update (its world transforms and layout); `appRoot` is the application's root.
  /// `view` maps the target's window pixels to where the overlay is drawn (the render
  /// view's fit; identity in the application's window): every point the overlay takes or
  /// gives is in those pixels, and the handles keep their size there.
  void show(flecs::entity target, flecs::entity appRoot, const IRenderer& renderer,
            const glm::mat3& view = glm::mat3{1.0F});
  /// The same for several: each is outlined (dimmed where a layout places it), with one upright
  /// frame around all, whose handles move, turn and scale them about its center. `elsewhere`: how
  /// many more are selected that this window or view does not show. target() is the first one
  /// then, area() the frame in the pixels the overlay is drawn in.
  void showGroup(std::span<const flecs::entity> members, std::size_t elsewhere, flecs::entity appRoot,
                 const IRenderer& renderer, const glm::mat3& view = glm::mat3{1.0F});
  void hide() {
    target_ = {};
    members_.clear();
  }
  /// Whether it shows several, and which.
  [[nodiscard]] bool group() const { return !members_.empty(); }
  [[nodiscard]] const std::vector<flecs::entity>& members() const { return members_; }
  [[nodiscard]] std::size_t elsewhere() const { return elsewhere_; }
  /// The frame of a group as a drag has moved, turned or scaled it; nullopt: around what is there.
  void carryFrame(const std::optional<glm::mat3>& by) { carried_ = by; }
  /// After show(): a small label beside `at` that says `text` (what a drag does; empty:
  /// none), kept inside `within`.
  void showReadout(const std::string& text, glm::vec2 at, const ClipRect& within, const IRenderer& renderer);
  /// What the label says ("": none).
  [[nodiscard]] std::string readout() const;
  /// Into the renderer's current surface, on the dev layer.
  void draw(IRenderer& renderer) const;
  /// Into the renderer's current surface, flattened onto `order`, cut to `clip` (the
  /// render view).
  void draw(IRenderer& renderer, const ClipRect& clip, const EffectiveDrawOrder& order) const;

  /// The handle under `point` (in the pixels the overlay is drawn in): the small
  /// handles first, then the move area (only where the target may be moved).
  [[nodiscard]] Handle hit(glm::vec2 point) const;
  /// The pointer's shape on `handle`, as the handle lies on screen: arrows the way it resizes
  /// or scales (`scales`: Alt is held, or the drag scales), NotAllowed where it changes nothing.
  [[nodiscard]] PointerShape pointerShape(Handle handle, bool scales) const;
  /// A shown handle's center in window coordinates (Move: the area's center).
  [[nodiscard]] std::optional<glm::vec2> position(Handle handle) const;

  [[nodiscard]] flecs::entity target() const { return target_.is_alive() ? target_ : flecs::entity{}; }
  [[nodiscard]] const HandleRules& rules() const { return rules_; }
  /// The target's drawn area in its own coordinates, as last shown.
  [[nodiscard]] const VisualArea& area() const { return area_; }
  /// Where the handles lie, in the target's own coordinates: on area(), but around it, with
  /// room between them, where the target is small on screen.
  [[nodiscard]] const VisualArea& handleArea() const { return handleArea_; }
  [[nodiscard]] flecs::entity root() const { return root_; }  // tests
  /// The point turns go about, in the target's own coordinates: the area's center for a
  /// free target until it is dragged elsewhere (kept while the same entity is selected),
  /// the origin for one a layout places (layout owns its position).
  [[nodiscard]] glm::vec2 pivot() const { return pivot_; }
  void setPivot(glm::vec2 local) { pivot_ = local; }
  /// The target's world transform as last shown, the view's in front.
  [[nodiscard]] const glm::mat3& world() const { return world_; }
  /// The view it was last shown through.
  [[nodiscard]] const glm::mat3& view() const { return view_; }

 private:
  // The frame and the handles on area_, through world_, as rules_ allow.
  void place();
  void showOutlines(std::span<const flecs::entity> members, flecs::entity appRoot, const IRenderer& renderer);

  static constexpr std::size_t kSizeHandles = 8;
  flecs::entity root_;   // not under the Inspector's root: drawn only by draw()
  flecs::entity frame_;  // the target's world transform
  flecs::entity border_;
  flecs::entity pivotDot_;
  flecs::entity stem_;   // from the top edge to the rotate handle
  flecs::entity rotate_;
  std::array<flecs::entity, kSizeHandles> sizes_;  // in Handle order, TopLeft first
  flecs::entity readout_;      // the label of a drag
  flecs::entity readoutText_;
  flecs::entity target_;
  HandleRules rules_;
  VisualArea area_;
  VisualArea handleArea_;
  bool pivotCovers_{false};  // the target is so small that its pivot would leave nothing to move it by
  glm::mat3 world_{1.0F};  // the target's, as shown (view x world transform)
  glm::mat3 view_{1.0F};
  glm::vec2 pivot_{0.0F};
  flecs::entity pivotFor_;  // the target the pivot was placed for
  // Several: they, an outline each (kept for the next ones), and what a drag did to the frame.
  std::vector<flecs::entity> members_;
  std::size_t elsewhere_{0};
  std::vector<flecs::entity> outlines_;
  std::optional<glm::mat3> carried_;
};

/// Those of `entities` a move of all moves: not placed by a layout (HandleRules::move), and not
/// inside another that moves, which takes them along.
[[nodiscard]] std::vector<flecs::entity> movable(std::span<const flecs::entity> entities, flecs::entity appRoot);

/// One drag of a handle of the overlay's target. The target's fields are written through
/// reflection's writeField() as the pointer moves (so the engine's rules apply: layout,
/// observers); finish() records the whole drag as one undo step.
///
/// Of several entities (SelectionOverlay::group()) all move, turn or scale about the frame's
/// center, one inside another only with that; what a layout places turns and scales in place and
/// is left out of a move.
///
/// Dragged in the preview of a template, the template's entity gets the values instead, as
/// they change: the preview follows with all other instances (syncTemplates), and has nothing
/// of its own.
class HandleDrag {
 public:
  /// Starts dragging `handle` (not None) at `point`, in the pixels the overlay is drawn in
  /// (through its view, which must stay the same during the drag). Alt held makes the size
  /// handles scale an entity they would resize. `instead`: the template's entity that the
  /// target stands for.
  HandleDrag(SelectionOverlay& overlay, Handle handle, glm::vec2 point, KeyModifiers modifiers,
             flecs::entity instead = {});
  /// The same for a group; `standsFor`: `instead` for each of them.
  HandleDrag(SelectionOverlay& overlay, Handle handle, glm::vec2 point, flecs::entity appRoot,
             const std::function<flecs::entity(flecs::entity)>& standsFor);

  /// The pointer is at `point`: moves, turns, scales or resizes the target. Shift keeps the
  /// aspect ratio when scaling and turns in 15-degree steps. A move starts only once the
  /// pointer went a few pixels (a click on the move area still selects).
  void update(glm::vec2 point, KeyModifiers modifiers);
  /// Ends the drag: one undo step on `history` when a field changed. Returns whether the
  /// drag started (for a move: the pointer went past its threshold).
  bool finish(UndoStack& history);

  /// Ends the drag as if it had not been: the target (or the pivot) is what it was at the
  /// start, and nothing is recorded.
  void cancel();
  /// What the drag has made of the target so far, once laid out: its position, its angle in
  /// degrees, its size, or its scale in percent; of a group how far it went, and how many
  /// stay where they are. Empty before a drag starts and for the pivot.
  [[nodiscard]] std::string readout() const;
  /// The pointer's shape during the drag, wherever the pointer is.
  [[nodiscard]] PointerShape pointerShape() const { return overlay_->pointerShape(handle_, mode_ == Mode::Scale); }
  /// Where the pointer was last.
  [[nodiscard]] glm::vec2 point() const { return point_; }

  [[nodiscard]] Handle handle() const { return handle_; }
  [[nodiscard]] bool started() const { return started_; }
  /// Whether it changes a template (`instead`).
  [[nodiscard]] bool ofTemplate() const { return instead_.is_valid() || (!members_.empty() && members_.front().ofTemplate()); }
  [[nodiscard]] glm::vec2 startPoint() const { return start_; }

 private:
  enum class Mode : std::uint8_t { Move, Turn, Scale, Resize, Pivot };

  // One of a group.
  HandleDrag(SelectionOverlay& overlay, Handle handle, Mode mode, glm::vec2 point, flecs::entity entity, flecs::entity instead,
             bool free);
  // What the entity is at the start of the drag.
  void remember();
  void updateGroup(glm::vec2 point, bool inSteps);
  // Turned by `angle` and scaled by `factor` on screen, where `change` puts its place.
  void changeInGroup(const glm::mat3& change, float angle, float factor);
  [[nodiscard]] std::string groupReadout() const;
  void record(UndoStack& history, const std::string& label);
  // update(), one per mode.
  void move(glm::vec2 point);
  void movePivot(glm::vec2 point) const;
  void turnTo(glm::vec2 point, bool inSteps);
  void scaleTo(glm::vec2 point, bool proportional);
  void resizeTo(glm::vec2 point, bool proportional);
  // The position that keeps the handle opposite the dragged one in place.
  [[nodiscard]] glm::vec2 keepingAnchor(glm::vec2 before, glm::vec2 after, glm::vec2 scale) const;

  [[nodiscard]] glm::vec2 pivotInParent() const;  // the pivot at the start, parent coordinates
  void writeTransform(const Transform2D& transform);
  void writeSize(glm::vec2 size, glm::bvec2 axes);
  void writeImageSize(glm::vec2 size, glm::bvec2 axes);

  // Gives the field of the template's entity a value unless it has it; `atStart`: the
  // target's is what it was, so the template's is as well.
  void passOn(flecs::entity component, const char* field, std::string json, bool atStart);

  SelectionOverlay* overlay_;
  flecs::entity entity_;
  flecs::entity instead_;
  Handle handle_;
  Mode mode_{Mode::Move};
  bool free_{false};  // the entity's position is its own (no layout places it)
  bool started_{false};
  glm::vec2 start_{0.0F};
  glm::vec2 point_{0.0F};
  glm::vec2 beside_{0.0F};  // from the target's edge to the size handle, own coordinates (handleArea())
  Transform2D transform_{};    // at the start
  glm::mat3 world_{1.0F};      // its world transform at the start
  glm::mat3 parent_{1.0F};     // the parent's part of it
  VisualArea area_{};          // the drawn area, own coordinates
  glm::vec2 rectSize_{0.0F};   // its LayoutRect, else its image's size (resize)
  glm::vec2 rectOrigin_{0.0F};  // where the entity's origin is on it, as a fraction (an image's pivot)
  glm::bvec2 resizable_{false};  // the axes a resize changes, as in HandleRules
  glm::bvec2 imageAxes_{false};  // ... through ImageVisual::size
  std::optional<glm::vec2> imageSize_;  // at the start (resize)
  LayoutItem item_{};          // at the start (resize)
  glm::vec2 pivot_{0.0F};      // turning: the pivot in own coordinates
  float lastAngle_{0.0F};      // turning: the pointer's angle about the pivot so far
  float turned_{0.0F};
  std::optional<std::string> transformBefore_;
  std::optional<std::string> layoutBefore_;
  std::optional<std::string> imageBefore_;  // ImageVisual::size
  // The fields of the template's entity that the drag may change, with their values as JSON.
  struct TemplateField {
    flecs::entity component;
    std::string name;
    std::string before;
    std::string written;
  };
  std::vector<TemplateField> templateFields_;
  std::vector<HandleDrag> members_;  // a group's: only these have an entity_ then
  bool group_{false};
  std::size_t placedByLayout_{0};    // how many of a group a move leaves where they are
  std::size_t elsewhere_{0};
  glm::vec2 moved_{0.0F};            // a group, on screen
  float viewScale_{1.0F};
  float factor_{1.0F};
};

/// Moves `entity` by `by` window pixels (as they lie on screen, through its parent's turn
/// and scale), as a step on `history` that merges with the one before (a held key; the
/// caller ends merging with UndoStack::endMerge). `shown`: the entity whose place on screen
/// counts, `entity` itself or what stands for it (a template's in its preview). Returns
/// whether it moved.
bool nudge(UndoStack& history, flecs::entity entity, flecs::entity shown, glm::vec2 by);
/// The same for several, as one step (movable() says which).
struct Nudged {
  flecs::entity entity;
  flecs::entity shown;
};
bool nudge(UndoStack& history, std::span<const Nudged> entities, glm::vec2 by);

}  // namespace plum::dev
