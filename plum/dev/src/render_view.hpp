// SPDX-License-Identifier: MPL-2.0
#pragma once

// The Inspector's render view (design note, part G and decision D8): an entity of the
// application and its subtree drawn on their own, fitted into a panel of the Inspector's
// window over a checkered backdrop that shows what is translucent. The subtree is drawn
// again from the application's world (drawSubtree), with its current layout, into the
// Inspector's surface after the Inspector's own scene: no render target.
//
// The view shows a root: the selected entity. A click in the view selects what is drawn
// there (see the Inspector) and leaves the root as it is; every other new selection (the
// entity tree, the breadcrumb, select mode in the application) becomes the root, and so
// does the selection when the "Show the selection" button is pressed. The Inspector draws the
// selection's handles and the hover outline over the view (handles.hpp, select_mode.hpp,
// through transform()).
//
// The view fits the root until it is zoomed or panned by hand (zoomAt, pan; the Inspector
// turns the wheel over the panel into these); then it keeps that view until the "Fit" button
// or a new root fits it again. The header shows the zoom.

#include <optional>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/scene.hpp"
#include "plum/render/renderer.hpp"
#include "panel_parts.hpp"

namespace plum::dev {

class RenderView {
 public:
  /// Builds the view (a header line and the panel) as a child of `parent` (in the
  /// Inspector's world).
  RenderView(flecs::entity parent, float textSize, const PinButton& pin);
  RenderView(const RenderView&) = delete;
  RenderView& operator=(const RenderView&) = delete;
  RenderView(RenderView&&) = delete;
  RenderView& operator=(RenderView&&) = delete;
  ~RenderView();

  /// Before the Inspector's update: picks the root for `selection` (an entity of the
  /// application's world; invalid: nothing selected) and updates what the header and the
  /// panel say.
  void refresh(flecs::entity selection, const IRenderer* renderer);
  /// After the Inspector's update and the application's layout: fits the root into the
  /// panel (`contentScale`: the Inspector window's, for whole pixels), unless frozen.
  void fit(const IRenderer* renderer, float contentScale);
  /// After the Inspector's draw, with the surface that shows the panel current: the
  /// backdrop and the root's subtree, through transform().
  void draw(IRenderer& renderer) const;

  /// The root is `entity` from now on, whatever is selected (invalid: it was deleted).
  void showPinned(flecs::entity entity) {
    pinned_ = true;
    root_ = entity;
  }
  /// Keeps the fit as it is (while a handle in the view is dragged: what is under the
  /// pointer must not move or zoom with the edit).
  void freeze(bool frozen) { frozen_ = frozen; }
  /// The root becomes `entity` (the "Show the selection" button).
  void showOnly(flecs::entity entity) { root_ = entity; }
  /// `entity` was selected by a click in the view: when it becomes the selection, the root
  /// stays (it lies inside it).
  void pickedInView(flecs::entity entity) { picked_ = entity; }
  /// Zooms by `factor` about `at` (Inspector window pixels; it stays where it is), within
  /// kMinHandZoom..kMaxHandZoom. From then on the view no longer fits the root by itself.
  void zoomAt(glm::vec2 at, float factor);
  /// Moves what the view shows by `by` (Inspector window pixels), as zoomAt.
  void pan(glm::vec2 by);
  /// Whether the panel shows (its tab is the selected one of its stack).
  [[nodiscard]] bool shown() const;
  /// Fits the root again (the "Fit" button).
  void fitAgain() {
    hand_.reset();
    fittedRoot_ = {};  // fitted anew, not kept
  }
  /// Whether the view was zoomed or panned by hand.
  [[nodiscard]] bool byHand() const { return hand_.has_value(); }
  /// The current zoom (1: as large as in the application; 0: the view draws nothing).
  [[nodiscard]] float zoom() const;

  /// The entity the view shows with its subtree (invalid: none).
  [[nodiscard]] flecs::entity root() const { return root_.is_alive() ? root_ : flecs::entity{}; }
  /// The panel: presses on it are the view's (it tracks the pointer).
  [[nodiscard]] flecs::entity panel() const { return panel_; }
  [[nodiscard]] flecs::entity showButton() const { return show_; }
  [[nodiscard]] flecs::entity fitButton() const { return fitButton_; }
  /// The zoom readout in the header ("250%").
  [[nodiscard]] flecs::entity zoomLabel() const { return zoomLabel_; }
  /// From the application's window pixels to the Inspector window's; nullopt when the view
  /// draws nothing.
  [[nodiscard]] std::optional<glm::mat3> transform() const { return transform_; }
  /// The panel's area, as far as it shows (Inspector window pixels) and where in the draw order the view draws
  /// (its overlays go above that).
  [[nodiscard]] const ClipRect& area() const { return area_; }
  [[nodiscard]] const EffectiveDrawOrder& order() const { return order_; }

  /// How much the fit may enlarge a small entity.
  static constexpr float kMaxZoom = 4.0F;
  /// The fit stays while fitting anew would move the entity's corners at most this far
  /// (Inspector pixels).
  static constexpr float kKeepPixels = 2.0F;
  /// How far the view may be zoomed by hand.
  static constexpr float kMinHandZoom = 1.0F / 32.0F;
  static constexpr float kMaxHandZoom = 64.0F;
  /// Room left free around the fitted entity, in the Inspector's pixels; more above it, for
  /// the selection's rotate handle.
  static constexpr float kMargin = 12.0F;
  static constexpr float kTopMargin = 36.0F;

 private:
  void showZoom();  // the zoom readout and the Fit button

  flecs::entity header_;
  flecs::entity caption_;
  flecs::entity show_;
  flecs::entity zoomLabel_;
  flecs::entity fitButton_;
  flecs::entity panel_;
  flecs::entity note_;
  flecs::entity root_;  // in the application's world
  flecs::entity selection_;
  flecs::entity picked_;  // selected by a click in the view
  flecs::entity pin_;
  bool pinned_{false};
  bool frozen_{false};
  std::optional<glm::mat3> transform_;
  std::optional<glm::mat3> hand_;  // zoomed or panned by hand, relative to the panel: kept instead of fitting
  std::optional<ClipRect> fitted_;  // the root's drawn bounds through the transform
  flecs::entity fittedRoot_;        // what the last fit was for (kept within kKeepPixels)
  ClipRect fittedArea_{};
  ClipRect area_{};
  EffectiveDrawOrder order_{};
};

}  // namespace plum::dev
