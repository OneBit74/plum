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
// selection's handles over the view (handles.hpp, through transform()).

#include <optional>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/scene.hpp"
#include "plum/render/renderer.hpp"

namespace plum::dev {

class RenderView {
 public:
  /// Builds the view (a header line and the panel) as a child of `parent` (in the
  /// Inspector's world).
  RenderView(flecs::entity parent, float textSize);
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

  /// Keeps the fit as it is (while a handle in the view is dragged: what is under the
  /// pointer must not move or zoom with the edit).
  void freeze(bool frozen) { frozen_ = frozen; }
  /// The root becomes `entity` (the "Show the selection" button).
  void showOnly(flecs::entity entity) { root_ = entity; }
  /// `entity` was selected by a click in the view: when it becomes the selection, the root
  /// stays (it lies inside it).
  void pickedInView(flecs::entity entity) { picked_ = entity; }

  /// The entity the view shows with its subtree (invalid: none).
  [[nodiscard]] flecs::entity root() const { return root_.is_alive() ? root_ : flecs::entity{}; }
  /// The panel: presses on it are the view's (it tracks the pointer).
  [[nodiscard]] flecs::entity panel() const { return panel_; }
  [[nodiscard]] flecs::entity showButton() const { return show_; }
  /// From the application's window pixels to the Inspector window's; nullopt when the view
  /// draws nothing.
  [[nodiscard]] std::optional<glm::mat3> transform() const { return transform_; }
  /// The panel's area (Inspector window pixels) and where in the draw order the view draws
  /// (its overlays go above that).
  [[nodiscard]] const ClipRect& area() const { return area_; }
  [[nodiscard]] const EffectiveDrawOrder& order() const { return order_; }

  /// How much the view may enlarge a small entity.
  static constexpr float kMaxZoom = 4.0F;
  /// Room left free around the fitted entity, in the Inspector's pixels; more above it, for
  /// the selection's rotate handle.
  static constexpr float kMargin = 12.0F;
  static constexpr float kTopMargin = 36.0F;
  /// The backdrop's squares.
  static constexpr float kCell = 8.0F;

 private:
  flecs::entity header_;
  flecs::entity caption_;
  flecs::entity show_;
  flecs::entity panel_;
  flecs::entity note_;
  flecs::entity root_;  // in the application's world
  flecs::entity selection_;
  flecs::entity picked_;  // selected by a click in the view
  bool frozen_{false};
  std::optional<glm::mat3> transform_;
  std::optional<ClipRect> fitted_;  // the root's drawn bounds through the transform
  ClipRect area_{};
  EffectiveDrawOrder order_{};
};

}  // namespace plum::dev
