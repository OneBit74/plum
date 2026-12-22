// SPDX-License-Identifier: MPL-2.0
#pragma once

// An entity of a template has no place in the application: to look at it and to drag its
// handles, the render view shows an instance made for that (outside the application's
// scene), whose entities stand for the template's.

#include <flecs.h>

#include "plum/ecs/ui.hpp"
#include "inspector_state.hpp"

namespace plum::dev {

class TemplatePreview {
 public:
  explicit TemplatePreview(InspectorState& state) : state_(state) {}

  /// The entity to show for `target`: itself, or for an entity of a template the one that
  /// stands for it in the preview, which is made when needed: laid out with the application
  /// (setDevRoots), without behaviors and what would reach out of it.
  flecs::entity standInFor(UiSystem& ui, flecs::entity target);
  void drop(UiSystem& ui);

  /// The previewed template's instance.
  [[nodiscard]] flecs::entity root() const;
  /// The template's entity that `entity` of the preview stands for (a widget's part: its
  /// widget's); invalid for the application's own entities.
  [[nodiscard]] flecs::entity standsFor(flecs::entity entity) const;
  /// The entity edits of `entity` go to: the template's, or itself.
  [[nodiscard]] flecs::entity edited(flecs::entity entity) const {
    const flecs::entity node = standsFor(entity);
    return node.is_valid() ? node : entity;
  }

 private:
  InspectorState& state_;
  flecs::entity holder_;  // in the application's world, around the instance
  flecs::entity template_;
};

}  // namespace plum::dev
