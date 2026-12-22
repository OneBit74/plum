// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: how the areas of plum/ecs describe their components for registerReflection()
// (reflection.hpp). Every area has a describe...() function next to its code; a new component
// is described in its area's: role, fields, which of them are colors, and its group.

#include <cstddef>
#include <cstdint>
#include <string_view>

#include <flecs.h>

#include "plum/ecs/reflection.hpp"

namespace plum::detail {

// Gives a component its role and returns it for describing its members.
template <typename C>
flecs::component<C> as(flecs::world& world, ComponentRole role) {
  flecs::component<C> component = world.component<C>();
  component.template set<Reflection>({role});
  return component;
}

template <typename... C>
void events(flecs::world& world) {
  (as<C>(world, ComponentRole::Event), ...);
}

template <typename... C>
void internal(flecs::world& world) {
  (as<C>(world, ComponentRole::Internal), ...);
}

inline constexpr ComponentRole kEditable = ComponentRole::Editable;
inline constexpr ComponentRole kComputed = ComponentRole::Computed;
inline constexpr ComponentRole kValue = ComponentRole::Value;

/// What an editable engine component is for, in the order of engineComponentGroups() (the
/// Inspector's "Add component" list groups by it). A new editable component belongs in one.
enum class ComponentGroup : std::uint8_t {
  Placement,
  Layout,
  Visuals,
  Theme,
  Input,
  FocusAndKeys,
  Controls,
  Panels,
  PopupsAndWindows,
  Other
};

template <typename... C>
void inGroup(flecs::world& world, ComponentGroup group) {
  const std::string_view name = engineComponentGroups()[static_cast<std::size_t>(group)];
  ((world.component<C>().template ensure<Reflection>().group = name), ...);
}

// The areas, in the order they are described: later ones use the types of earlier ones.
void describeCore(flecs::world& world);           // core_reflection.cpp
void describeWidgets(flecs::world& world);        // widgets/widgets_reflection.cpp
void describeAccessibility(flecs::world& world);  // accessibility.cpp
void describeNativeWindows(flecs::world& world);  // native_window.cpp
void describePersistence(flecs::world& world);    // persistence.cpp
void describeTemplates(flecs::world& world);      // templates_reflection.cpp

}  // namespace plum::detail
