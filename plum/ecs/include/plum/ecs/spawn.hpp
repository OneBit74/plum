// SPDX-License-Identifier: MPL-2.0
#pragma once

// Composing entities from component values in one call:
//
//   spawn(panel, surface(ThemeColor::Raised, ThemeRadius::Window),
//         LayoutItem{SizeRule::grow(), SizeRule::fixed(64)}, ClipsChildren{});
//
// instead of a chain of set<C>({...}) calls. Bundles (structs derived from Bundle) group
// components that go together; no reflection is needed (C++26 structured binding packs).

#include <optional>
#include <type_traits>
#include <utility>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/theme.hpp"

namespace plum {

/// The base of a bundle: a struct whose data members are components (or bundles) that
/// compose() and spawn() put on the entity one by one, in declaration order. The members
/// must be public and declared in the struct itself. Designated initializers skip the
/// (empty) base: `Card{.box = {...}}`.
///
///     struct Card : Bundle {
///       LayoutContainer layout{.padding = glm::vec4{8}};
///       BoxVisual box{};
///       Themed theme{.box = ThemeColor::Raised, .radius = ThemeRadius::Window};
///     };
struct Bundle {};
template <class T>
concept BundleType = std::is_base_of_v<Bundle, std::remove_cvref_t<T>>;

namespace detail {

template <class C>
void composeOne(flecs::entity entity, C&& component) {
  using T = std::remove_cvref_t<C>;
  if constexpr (BundleType<T>) {
    auto&& [... parts] = component;
    (composeOne(entity, std::forward_like<C>(parts)), ...);
  } else if constexpr (std::is_empty_v<T>) {
    entity.add<T>();  // a tag: flecs cannot set a value of an empty type
  } else {
    entity.set<T>(std::forward<C>(component));
  }
}

}  // namespace detail

/// Puts each argument on `entity`, left to right: a component is set (an empty one, a tag,
/// is added), a bundle puts its members. Setting runs the same observers as set<C>(), so
/// widgets are set up as usual. Returns `entity`.
template <class... Components>
flecs::entity compose(flecs::entity entity, Components&&... components) {
  (detail::composeOne(entity, std::forward<Components>(components)), ...);
  return entity;
}

/// A new child entity of `parent` with `components` (see compose). Inside a layout
/// container it is laid out once a visual or layout component gives it a Transform2D.
template <class... Components>
flecs::entity spawn(flecs::entity parent, Components&&... components) {
  return compose(parent.world().entity().child_of(parent), std::forward<Components>(components)...);
}

// ---- Common combinations -----------------------------------------------------------------

/// The container of things beside each other on one line: a row, `gap` pixels apart, centered across it.
///
///     const flecs::entity buttons = spawn(window, rowLayout());
[[nodiscard]] inline LayoutContainer rowLayout(float gap = 8.0F) {
  return {.direction = LayoutDirection::Row, .gap = gap, .align = LayoutAlign::Center};
}

/// A box in a theme color: a BoxVisual whose color (and corner radius) Themed sets.
struct Surface : Bundle {
  BoxVisual box{};
  Themed theme{};
};
[[nodiscard]] inline Surface surface(ThemeColor color, std::optional<ThemeRadius> radius = {}) {
  return {.theme = {.box = color, .radius = radius}};
}

/// Placed by hand at `position` (in the parent's coordinates) inside a layout container,
/// which leaves it where it is.
struct FloatingAt : Bundle {
  Floating floating{};
  Transform2D transform{};
};
[[nodiscard]] inline FloatingAt floatingAt(glm::vec2 position) { return {.transform = {.position = position}}; }

}  // namespace plum
