// SPDX-License-Identifier: MPL-2.0
#pragma once

// Reflection: the engine's components described field by field, so tools (the Inspector,
// later templates and undo) can read and write any field by name without knowing its C++
// type (design: docs/design/dev-mode-and-templates.md, part C).
//
// The descriptions are flecs meta (names, types and offsets of the members, on the
// component's entity). Values travel as JSON text, flecs' format for them:
//
//     plum::registerReflection(world);  // once; dev::install does it for the application
//     std::optional<std::string> size = plum::readField<plum::BoxVisual>(box, "size");  // {"x":40, "y":20}
//     plum::writeField<plum::BoxVisual>(box, "size.x", "60");
//
// Every engine component has a role (ComponentRole): editable components are described
// with the fields an application sets (not the engine's bookkeeping inside them), computed
// ones with what the engine writes. Fields of types JSON cannot carry (callbacks, image and
// font handles, Path) are left out; their components keep a path field where one exists.

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/ecs/linked.hpp"

namespace plum {

/// What a component is to tools.
enum class ComponentRole : std::uint8_t {
  Editable,  // set by the application: shown and edited
  Computed,  // written by the engine (LayoutRect, WorldTransform2D): shown, not edited
  Internal,  // the engine's bookkeeping (widget parts and state, singletons): not shown
  Event,     // an event type: never on an entity
  Value,     // a type of fields (SizeRule, Stroke, enums): not a component of its own
};

/// On a component's entity: its role (registerReflection() sets it for the engine's
/// components, reflect() for the application's).
struct Reflection {
  ComponentRole role{ComponentRole::Editable};
  /// What the component is for, for tools that list components (the Inspector's "Add
  /// component" list groups by it): one of engineComponentGroups() for the engine's
  /// editable components, any name for the application's; empty = none.
  std::string group{};
};

/// The groups of the engine's editable components, in the order tools list them:
/// Placement, Layout, Visuals, Theme, Input, Focus and keys, Controls, Panels, Popups and
/// windows, Other.
[[nodiscard]] std::span<const std::string_view> engineComponentGroups();
/// The component's group (Reflection::group); empty when it has none.
[[nodiscard]] std::string componentGroup(flecs::entity component);

/// On the type entity of a described std::optional (reflectOptional()): the type of its
/// value. Tools tell optionals (JSON [] or [value]) from lists by it.
struct OptionalType {
  flecs::entity_t value{0};
};

/// On a described type's entity: which of its members hold colors (glm::vec4 in straight
/// RGBA, or optionals of them). Tools offer a color picker for them. See markColors().
struct ColorMembers {
  std::vector<std::string> names;
};

/// Marks members of a described type (a component or a value type such as Stroke) as
/// colors; registerReflection() marks the engine's.
void markColors(flecs::entity type, std::initializer_list<std::string_view> members);
/// Whether `member` of `type` was marked as a color.
[[nodiscard]] bool isColorMember(flecs::entity type, std::string_view member);

/// Describes the engine's components to flecs (idempotent; it adds nothing to a world that
/// does not call it, and only tools need it). Also describes the value types used in them:
/// glm vectors, std::string, std::optional (a list of zero or one values: [] or [value]),
/// std::vector, enums by their names, entities by their path.
void registerReflection(const flecs::world& world);

/// Describes std::optional<T> for member() (T described first).
template <typename T>
flecs::entity reflectOptional(const flecs::world& world);
/// Describes std::vector<T> for member() (T described first).
template <typename T>
flecs::entity reflectVector(const flecs::world& world);

/// An application component for tools: gives it `role` and returns the flecs builder to
/// describe its fields with, e.g. reflect<Health>(world).member(&Health::value, "value").
/// `group` sorts it in tools' lists (reflect<Health>(world, ComponentRole::Editable,
/// "Gameplay")); without one it is listed under "Application".
/// Runs registerReflection() first, so the engine's value types can be used.
template <typename C>
flecs::component<C> reflect(const flecs::world& world, ComponentRole role = ComponentRole::Editable,
                            std::string group = {}) {
  registerReflection(world);
  flecs::component<C> component = world.component<C>();
  component.template set<Reflection>({role, std::move(group)});
  return component;
}

/// The component's role; nullopt for components nobody described (application components
/// without reflect(): tools show them by name and size).
[[nodiscard]] std::optional<ComponentRole> componentRole(flecs::entity component);

/// A described field: a member of the component or, with a dotted path, of a member.
struct FieldInfo {
  std::string name;
  flecs::entity type;  // the member's flecs type (f32, flecs.meta.string, plum.SizeRule, ...)
};

/// The described members of a component, in declaration order (empty when it has none).
[[nodiscard]] std::vector<FieldInfo> fieldsOf(flecs::entity component);

/// The value of a field of `entity`'s `component` as JSON: `path` names a member, dotted for
/// members of members ("size.x"); empty: the whole component (its described fields).
/// nullopt when the entity lacks the component or the path names no described field.
[[nodiscard]] std::optional<std::string> readField(flecs::entity entity, flecs::entity component,
                                                   std::string_view path);

/// Writes a field from JSON (as readField() gives it; an object may name only some members,
/// and members the type does not have are skipped)
/// and applies the engine's rules for changes made from outside: the component counts as
/// modified (as with set(): observers such as asset loading and widget updates see it) and
/// the entity's layout root is laid out again. Nothing changes when the JSON does not fit.
/// Only editable components are written. Returns whether the value was written.
bool writeField(flecs::entity entity, flecs::entity component, std::string_view path, std::string_view json);

template <typename C>
[[nodiscard]] std::optional<std::string> readField(flecs::entity entity, std::string_view path) {
  return readField(entity, entity.world().component<C>(), path);
}

template <typename C>
bool writeField(flecs::entity entity, std::string_view path, std::string_view json) {
  return writeField(entity, entity.world().component<C>(), path, json);
}

// --- Implementation ---

template <typename T>
flecs::entity reflectOptional(const flecs::world& world) {
  flecs::component<std::optional<T>> type = world.component<std::optional<T>>();
  type.template set<OptionalType>({world.component<T>().id()});
  type.opaque(flecs::world{world}.vector<T>())
      .serialize([](const flecs::serializer* s, const std::optional<T>* value) {
        return value->has_value() ? s->value(**value) : 0;
      })
      .count([](const std::optional<T>* value) -> std::size_t { return value->has_value() ? 1 : 0; })
      .resize([](std::optional<T>* value, std::size_t count) {
        if (count == 0) {
          value->reset();
        } else if (!value->has_value()) {
          value->emplace();
        }
      })
      .ensure_element([](std::optional<T>* value, std::size_t /*index*/) -> void* {
        if (!value->has_value()) {
          value->emplace();
        }
        return &**value;
      });
  return type;
}

template <typename T>
flecs::entity reflectVector(const flecs::world& world) {
  flecs::component<std::vector<T>> type = world.component<std::vector<T>>();
  type.opaque(flecs::world{world}.vector<T>())
      .serialize([](const flecs::serializer* s, const std::vector<T>* value) {
        for (const T& element : *value) {
          s->value(element);
        }
        return 0;
      })
      .count([](const std::vector<T>* value) { return value->size(); })
      .resize([](std::vector<T>* value, std::size_t count) { value->resize(count); })
      .ensure_element([](std::vector<T>* value, std::size_t index) -> void* {
        if (value->size() <= index) {
          value->resize(index + 1);
        }
        return &(*value)[index];
      });
  return type;
}

}  // namespace plum
