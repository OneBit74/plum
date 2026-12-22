// SPDX-License-Identifier: MPL-2.0
// Reflection of the engine's components (flecs meta). See reflection.hpp.
#include "plum/ecs/reflection.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

#include <glm/glm.hpp>

#include "describe.hpp"
#include "value_json.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/templates.hpp"

namespace plum {
namespace {

// By detail::ComponentGroup.
constexpr std::array<std::string_view, 10> kGroups{"Placement", "Layout", "Visuals", "Theme",
                                                   "Input", "Focus and keys", "Controls", "Panels",
                                                   "Popups and windows", "Other"};

// Marks a world whose components are described.
struct ReflectionRegistered {};

void registerValueTypes(flecs::world& world) {
  world.component<std::string>()
      .opaque(flecs::String)
      .serialize([](const flecs::serializer* s, const std::string* value) {
        const char* text = value->c_str();
        return s->value(flecs::String, static_cast<const void*>(&text));
      })
      .assign_string([](std::string* value, const char* text) { *value = text; })
      .assign_null([](std::string* value) { value->clear(); });
  world.component<glm::vec2>().member<float>("x").member<float>("y");
  world.component<glm::vec3>().member<float>("x").member<float>("y").member<float>("z");
  world.component<glm::vec4>().member<float>("x").member<float>("y").member<float>("z").member<float>("w");
  world.component<glm::bvec2>().member<bool>("x").member<bool>("y");
  world.component<glm::mat3>().array<glm::vec3>(3);  // columns
  reflectOptional<float>(world);
  reflectOptional<glm::vec2>(world);
  reflectOptional<glm::vec4>(world);
  reflectVector<float>(world);
  reflectVector<int>(world);
  reflectVector<std::string>(world);
  reflectVector<flecs::entity>(world);
}

}  // namespace

void registerReflection(flecs::world& world) {
  if (world.has<ReflectionRegistered>()) {
    return;
  }
  world.component<Reflection>();
  world.component<OptionalType>();
  world.component<ColorMembers>();
  world.add<ReflectionRegistered>();
  registerValueTypes(world);
  detail::internal<Reflection, OptionalType, ColorMembers>(world);
  detail::describeCore(world);
  detail::describeWidgets(world);
  detail::describeAccessibility(world);
  detail::describeNativeWindows(world);
  detail::describePersistence(world);
  detail::describeTemplates(world);
}

void markColors(flecs::entity type, std::initializer_list<std::string_view> members) {
  ColorMembers& colors = type.ensure<ColorMembers>();
  for (const std::string_view member : members) {
    if (!std::ranges::contains(colors.names, member)) {
      colors.names.emplace_back(member);
    }
  }
  type.modified<ColorMembers>();
}

bool isColorMember(flecs::entity type, std::string_view member) {
  const ColorMembers* colors = type.is_valid() ? type.try_get<ColorMembers>() : nullptr;
  return colors != nullptr && std::ranges::contains(colors->names, member);
}

std::span<const std::string_view> engineComponentGroups() { return kGroups; }

std::string componentGroup(flecs::entity component) {
  const Reflection* reflection = component.is_valid() ? component.try_get<Reflection>() : nullptr;
  return reflection != nullptr ? reflection->group : std::string{};
}

std::optional<ComponentRole> componentRole(flecs::entity component) {
  if (const Reflection* reflection = component.try_get<Reflection>(); reflection != nullptr) {
    return reflection->role;
  }
  // The engine's implementation details (plum::detail, anonymous namespaces: clang names
  // them "(anonymous namespace)", GCC "{anonymous}").
  const std::string path = component.path(".", "").c_str();
  if (path.starts_with("plum.") &&
      (path.find(".detail.") != std::string::npos || path.find("(anonymous namespace)") != std::string::npos ||
       path.find("{anonymous}") != std::string::npos)) {
    return ComponentRole::Internal;
  }
  return std::nullopt;
}

std::vector<FieldInfo> fieldsOf(flecs::entity component) {
  std::vector<FieldInfo> fields;
  const EcsStruct* description = component.try_get<EcsStruct>();
  if (description == nullptr) {
    return fields;
  }
  const flecs::world world = component.world();
  const auto* members = static_cast<const ecs_member_t*>(description->members.array);
  for (std::int32_t i = 0; i < description->members.count; ++i) {
    fields.push_back({.name = members[i].name, .type = world.entity(members[i].type)});
  }
  return fields;
}

std::optional<std::string> readField(flecs::entity entity, flecs::entity component, std::string_view path) {
  if (!entity.is_alive() || !component.is_valid() || !entity.has(component)) {
    return std::nullopt;
  }
  const flecs::world world = entity.world();
  if (!component.has<EcsStruct>() && !component.has<EcsOpaque>() && !component.has<EcsPrimitive>() &&
      !component.has<EcsEnum>()) {
    return std::nullopt;  // not described
  }
  // Reading through a cursor needs a mutable pointer; the value is not changed.
  void* value = const_cast<void*>(entity.get(component));
  const std::optional<detail::ValueLocation> field = detail::locateMember(world, component, value, path);
  return field ? detail::valueToJson(world, field->type, field->pointer) : std::nullopt;
}

bool writeField(flecs::entity entity, flecs::entity component, std::string_view path, std::string_view json) {
  if (!entity.is_alive() || !component.is_valid() || !entity.has(component) ||
      componentRole(component) != ComponentRole::Editable) {
    return false;
  }
  const flecs::world world = entity.world();
  void* value = ecs_get_mut_id(world, entity, component);
  const std::optional<detail::ValueLocation> field = detail::locateMember(world, component, value, path);
  if (!field) {
    return false;
  }
  // Parse into a copy and move it in only when the whole text fit: a failed parse leaves
  // the field as it was.
  detail::ScratchValue copy{world, *field};
  if (!copy.parse(json)) {
    return false;
  }
  copy.copyTo(field->pointer);
  entity.modified(component);
  markLayoutDirty(entity);
  if (entity.has(flecs::Prefab)) {
    templateChanged(entity);  // a template's entity: its instances follow
  }
  return true;
}

}  // namespace plum
