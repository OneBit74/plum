// SPDX-License-Identifier: MPL-2.0
#pragma once

// The Inspector's select mode (design note, part D; decisions D5 and D6): clicks in the
// application's windows select what is drawn there, and the entity under the pointer is
// outlined with a label. The outline is a small scene in the Inspector's world, drawn over
// the application into the window that shows the entity.

#include <optional>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/scene.hpp"
#include "plum/render/renderer.hpp"

namespace plum::dev {

/// What a click selects (D6): the topmost visual at the point (pickVisual); a click on the
/// same place as the last one (within a few pixels, same window) while the selection is
/// that visual or one of its ancestors steps up to the selection's parent instead, so
/// repeated clicks walk up to the window's root.
class ClickPicker {
 public:
  /// The entity a click at `point` in the window whose scene is `windowRoot` selects
  /// (invalid: nothing is drawn there), given what is `selected` now.
  [[nodiscard]] flecs::entity click(flecs::entity windowRoot, glm::vec2 point, flecs::entity selected,
                                    const IRenderer* renderer);
  /// The next click is not "the same place again" (after a drag of the selection).
  void forget() { last_.reset(); }

 private:
  std::optional<glm::vec2> last_;
  flecs::entity_t lastWindow_{0};
};

/// The hover outline (the entity's visual area, turned and scaled as drawn, tinted) and a
/// label with its line, size and scale, kept inside the window.
class HoverOverlay {
 public:
  HoverOverlay(const flecs::world& world, float textSize);

  /// Outlines `target` of the application's world (invalid: nothing), seen through `view`
  /// (from the target's window pixels to where the overlay is drawn: the render view's
  /// transform; identity in the application's window), with the label kept inside `within`
  /// (the window; the render view's panel); call after the application's update (its world
  /// transforms).
  void show(flecs::entity target, const ClipRect& within, const IRenderer& renderer,
            const glm::mat3& view = glm::mat3{1.0F});
  void hide() { target_ = {}; }
  /// Into the renderer's current surface.
  void draw(IRenderer& renderer) const;
  /// Into the renderer's current surface on one layer and stack (`order`), clipped (over the
  /// render view).
  void draw(IRenderer& renderer, const ClipRect& clip, const EffectiveDrawOrder& order) const;
  [[nodiscard]] flecs::entity target() const { return target_; }
  /// The label's text (tests).
  [[nodiscard]] std::string label() const;
  /// The overlay's top entity in the Inspector's world (tests).
  [[nodiscard]] flecs::entity root() const { return root_; }

 private:
  float textSize_;
  flecs::entity root_;   // not under the Inspector's root: drawn only by draw()
  flecs::entity frame_;  // the target's world transform
  flecs::entity fill_;
  flecs::entity border_;
  flecs::entity tag_;    // the label's box, placed in window coordinates
  flecs::entity text_;
  flecs::entity target_;
};

}  // namespace plum::dev
