// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: what a widget gives the entity it is on (a slider's Interactive, a pane's
// LayoutItem) is no change somebody made to an instance of a template. The widgets note it
// here while they do it, on instances only; changesOf() (templates.hpp) leaves it out.

#include <initializer_list>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include <flecs.h>

namespace plum::detail {

/// On entities of instances whose widgets gave them something.
struct GivenByWidgets {
  struct Given {
    flecs::entity_t component{0};
    /// The entity had none before. Then `value` is what the widget gave it (null: a tag, or
    /// `keepsAll`): with another one now somebody changed it.
    bool added{false};
    /// The widget's component: without it on the entity this is left over (0: always the
    /// widget's, e.g. a split's on its panes).
    flecs::entity_t by{0};
    std::shared_ptr<void> value{};
    /// Fields the widget goes on writing, or all of them and whether the component is there.
    std::vector<std::string_view> keeps{};
    bool keepsAll{false};
  };
  std::vector<Given> given;

  [[nodiscard]] const Given* find(flecs::entity_t component) const;
};

/// Singleton: the component that entities have which are to be noted for (the templates set
/// InstanceOf), and which components count (not a widget's own bookkeeping, which may not even
/// be copyable). Without it nothing is.
struct NotesGivenOn {
  flecs::entity_t component{0};
  bool (*counts)(flecs::entity component){nullptr};
};

/// Whether it is noted what widgets give `entity`.
[[nodiscard]] bool isNotedFor(flecs::entity entity);
/// The components `entity` has, as their ids ascend.
[[nodiscard]] std::vector<flecs::entity_t> componentsOf(flecs::entity entity);
/// Notes what `entity` has beyond `before`.
void noteGivenSince(flecs::entity entity, flecs::entity_t by, const std::vector<flecs::entity_t>& before);

/// Runs `give`, widget code, and notes what it gave `entity`. For entities that are not noted
/// for it only runs it. `by`: see Given.
template <typename Give>
void noteWhatGives(flecs::entity entity, flecs::entity_t by, Give&& give) {
  if (!isNotedFor(entity)) {
    std::forward<Give>(give)();
    return;
  }
  const std::vector<flecs::entity_t> before = componentsOf(entity);
  std::forward<Give>(give)();
  noteGivenSince(entity, by, before);
}

/// For an observer of the component `by`, whose changes come later: notes that it gives
/// `entity` the component `component` with `value`. An instance is not known as one yet when
/// its components are added, so this notes for every entity (once there are templates).
void noteGiven(flecs::entity entity, flecs::entity_t by,
               std::initializer_list<std::pair<flecs::entity_t, const void*>> components);

/// Notes that a widget keeps writing the fields `keeps` of `component` on `entity`; none: the
/// whole component, also whether it is there.
void noteKept(flecs::entity entity, flecs::entity_t component, std::initializer_list<std::string_view> keeps = {});

}  // namespace plum::detail
