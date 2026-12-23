// SPDX-License-Identifier: MPL-2.0
#pragma once

// Internal: how the areas of plum/ecs describe their components for registerReflection()
// (reflection.hpp). Every area has a describe...() function next to its code; a new component
// is described in its area's: role, fields, which of them are colors, and its group. The
// functions are added to the world (addDescriptions()): reflection.cpp knows none of the
// areas but the core.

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

/// Whether `component` is flecs' own (OrderedChildren, Prefab, Disabled...) and described by
/// nobody.
[[nodiscard]] bool isFlecsOwn(flecs::entity component);

/// Adds an area's descriptions to the world: they run in registerReflection(), in the order
/// they were added, or at once in a world that is described already. Adding a function again
/// changes nothing.
void addDescriptions(flecs::world& world, void (*describe)(flecs::world& world));

/// Adds what is to happen after writeField() changed a component of `entity` (a template's
/// instances follow). Adding a function again changes nothing.
void addFieldWritten(flecs::world& world, void (*written)(flecs::entity entity));

/// Adds the descriptions of everything built on the core (areas.cpp, the one place that names
/// the areas). registerReflection() calls it, so that a world without a UiSystem is described
/// as a whole too.
void addEngineAreas(flecs::world& world);

/// The core's components (core_reflection.cpp): described first, the areas use their types.
void describeCore(flecs::world& world);
void describeAccessibility(flecs::world& world);  // accessibility.cpp
void describeNativeWindows(flecs::world& world);  // native_window.cpp
void describeUiTextures(flecs::world& world);     // ui_texture.cpp
void describePersistence(flecs::world& world);    // persistence.cpp

}  // namespace plum::detail
