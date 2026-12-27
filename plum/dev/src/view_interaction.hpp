// SPDX-License-Identifier: MPL-2.0
#pragma once

// The render view (render_view.hpp) as a place to work in: clicks select what is drawn
// there, the selection's handles move, scale and turn it, arrow keys nudge it, and the
// wheel, Space and the middle button zoom and pan. Entities of a template are shown and
// edited through their stand-ins (template_preview.hpp).

#include <memory>
#include <optional>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/interaction.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/render/renderer.hpp"
#include "app_selection.hpp"
#include "handles.hpp"
#include "inspector_state.hpp"
#include "render_view.hpp"
#include "select_mode.hpp"
#include "template_preview.hpp"

namespace plum::dev {

class ViewInteraction {
 public:
  /// `pinned`: the entity it always shows, else the selection.
  ViewInteraction(InspectorState& state, const AppSelection& app, TemplatePreview& preview,
                  const flecs::world& inspectorWorld, flecs::entity pinned = {});

  /// Builds the view in `page` (the Inspector's window opens).
  void open(flecs::entity page, float textSize, const PinButton& pin);
  /// The Inspector closes: first the drags end (what was dragged stays, as an undo step; a
  /// template, whose preview goes, is what it was before the drag), then, after the window's entities are gone, the view goes.
  void endDrags();
  void close();
  /// Deletes its outlines and handles too: it is not opened again.
  void discard();
  /// The view while it is open, else null.
  [[nodiscard]] RenderView* view() const { return view_.get(); }

  /// Shows the selection, or what stands for it (the view is open).
  void showSelection(UiSystem& ui);
  /// What the view shows as the selection.
  [[nodiscard]] flecs::entity shown() const { return shown_; }
  /// What the view should show for that: of several of the scene the entity around all of them.
  [[nodiscard]] flecs::entity toShow() const;

  /// The pointer of the view's window: the middle button held over the view pans it, from wherever the focus is. No widget
  /// gets that button, so `pointer` is the one of the window that shows the view.
  void updateMiddlePan(const PointerState& pointer);
  [[nodiscard]] bool middlePanning() const { return middlePan_.has_value(); }
  /// The next click on the same place selects, it does not step up to the parent.
  void forgetClick() { picker_.forget(); }

  [[nodiscard]] bool dragging() const { return drag_.has_value(); }
  [[nodiscard]] bool draggingPivot() const { return drag_ && drag_->handle() == Handle::Pivot; }
  /// Everything is as it was before the drag.
  void cancelDrag();

  // After the application's layout and the view's fit, in this order.
  /// The selection's handles, when the view shows it (its root or inside it); returns whether.
  bool showHandles(const IRenderer& renderer);
  void setPivot(glm::vec2 local, const IRenderer& renderer);
  /// What a drag has made of the selection so far, beside the pointer.
  void showReadout(const IRenderer& renderer);
  /// Outlines what is under the pointer, or `dropTarget` when valid (where a dragged file
  /// would go), and gives the pointer the shape for the handle it is on.
  void updateHover(flecs::entity dropTarget, const IRenderer& renderer);
  /// The view and the overlays over it; the surface that shows it is current.
  void draw(IRenderer& renderer) const;

  [[nodiscard]] const SelectionOverlay& handles() const { return handles_; }
  [[nodiscard]] const HoverOverlay& hover() const { return hover_; }

 private:
  void onPointer(const PointerHeld& held);
  void onWheel(const WheelTurned& wheel);
  void onKey(KeyInput& input);
  void pan(glm::vec2& last, glm::vec2 now);
  void endDrag();
  void showPinned(UiSystem& ui);
  void showPointerShape(Handle under);
  void selectAt(glm::vec2 at, const glm::mat3& view);
  /// From the application's window pixels to the Inspector window's.
  [[nodiscard]] std::optional<glm::mat3> transform() const { return view_ ? view_->transform() : std::nullopt; }

  InspectorState& state_;
  const AppSelection& app_;
  TemplatePreview& preview_;
  const flecs::world& world_;  // the Inspector's
  flecs::entity pinned_;
  // What handles belong to: shown_, or all of several where the view shows them.
  [[nodiscard]] std::vector<flecs::entity> shownHere() const;

  flecs::entity shown_;  // in the application's world
  std::vector<flecs::entity> shownWith_;  // what stands for the others of several
  SelectionOverlay handles_;  // the selection's, through the view's fit
  HoverOverlay hover_;
  std::optional<HandleDrag> drag_;
  ClickPicker picker_;
  glm::vec2 releasedAt_{0.0F};  // where the last press on the view was released
  bool held_{false};   // a press on the view is held
  bool space_{false};  // Space is held in the view: a drag pans
  std::optional<glm::vec2> spacePan_;   // panning by such a drag: where the pointer was last
  std::optional<glm::vec2> middlePan_;  // ... by the middle button
  bool middleWasDown_{false};
  KeyModifiers modifiers_{};  // held now
  std::unique_ptr<RenderView> view_;  // last: its panel's handlers use the rest
};

}  // namespace plum::dev
