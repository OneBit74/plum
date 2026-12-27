// SPDX-License-Identifier: MPL-2.0
#pragma once

// An entity of a template has no place in the application: to look at it and to drag its
// handles, the render view shows an instance made for that (outside the application's
// scene), whose entities stand for the template's. Each template that is looked at has one,
// however many views show it.

#include <span>
#include <vector>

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
  /// The same for more entities of the template `target` is one of, once standInFor() has made
  /// its preview: those that have one that stands for them.
  [[nodiscard]] std::vector<flecs::entity> standInsFor(flecs::entity target, std::span<const flecs::entity> more) const;
  /// The previews of other templates than these go: what no view shows any more.
  void keepOnly(UiSystem& ui, std::span<const flecs::entity> templates);

  /// The instance that previews `templ`; invalid: none.
  [[nodiscard]] flecs::entity root(flecs::entity templ) const;
  /// The template's entity that `entity` of the preview stands for (a widget's part: its
  /// widget's); invalid for the application's own entities.
  [[nodiscard]] flecs::entity standsFor(flecs::entity entity) const;
  /// The entity edits of `entity` go to: the template's, or itself.
  [[nodiscard]] flecs::entity edited(flecs::entity entity) const {
    const flecs::entity node = standsFor(entity);
    return node.is_valid() ? node : entity;
  }

 private:
  struct Preview {
    flecs::entity templ;
    flecs::entity holder;  // in the application's world, around the instance
  };
  void showTo(UiSystem& ui) const;  // lays them out with the application

  InspectorState& state_;
  std::vector<Preview> previews_;
};

}  // namespace plum::dev
