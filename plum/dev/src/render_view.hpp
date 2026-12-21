#pragma once

// The Inspector's render view (design note, part G and decision D8): the selected entity
// and its subtree drawn on their own, fitted into a panel of the Inspector's window over a
// checkered backdrop that shows what is translucent. The subtree is drawn again from the
// application's world (drawSubtree), with its current layout, into the Inspector's surface
// after the Inspector's own scene: no render target.

#include <optional>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/render/renderer.hpp"

namespace plum::dev {

class RenderView {
 public:
  /// Builds the panel as a child of `parent` (in the Inspector's world).
  RenderView(flecs::entity parent, float textSize);
  RenderView(const RenderView&) = delete;
  RenderView& operator=(const RenderView&) = delete;
  RenderView(RenderView&&) = delete;
  RenderView& operator=(RenderView&&) = delete;
  ~RenderView();

  /// Before the Inspector's update: what the panel says when it cannot draw `target` (an
  /// entity of the application's world; invalid: nothing selected).
  void refresh(flecs::entity target, const IRenderer* renderer);
  /// After the Inspector's draw, with the surface that shows the panel current: the
  /// backdrop and `target`'s subtree, fitted into the panel.
  void draw(flecs::entity target, IRenderer& renderer);

  [[nodiscard]] flecs::entity panel() const { return panel_; }
  /// The last draw's transform from the application's window pixels to the Inspector
  /// window's; nullopt when it drew nothing.
  [[nodiscard]] std::optional<glm::mat3> transform() const { return transform_; }

  /// How much the view may enlarge a small entity.
  static constexpr float kMaxZoom = 4.0F;
  /// Room left free around the fitted entity, in the Inspector's pixels.
  static constexpr float kMargin = 8.0F;
  /// The backdrop's squares.
  static constexpr float kCell = 8.0F;

 private:
  flecs::entity panel_;
  flecs::entity note_;
  std::optional<glm::mat3> transform_;
};

}  // namespace plum::dev
