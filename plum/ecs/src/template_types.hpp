#pragma once

// What the reader and the writer of template files (template_file.cpp, template_writer.cpp)
// share: names of described types as C++ spells them.

#include <cstdint>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/components.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/widgets.hpp"

namespace plum::detail {

// A value of a described type, the type's default at first.
class OwnedValue {
 public:
  OwnedValue(const flecs::world& world, flecs::entity type) : world_{world}, value_{ecs_value_new(world, type)} {}
  ~OwnedValue() { ecs_value_fini(world_, &value_); }
  OwnedValue(const OwnedValue&) = delete;
  OwnedValue& operator=(const OwnedValue&) = delete;
  [[nodiscard]] void* get() const { return value_.ptr; }
  void copyTo(void* target) const {
    ecs_value_t to{.type = value_.type, .ptr = target};
    ecs_value_copy(world_, &to, &value_);
  }

 private:
  flecs::world world_;
  ecs_value_t value_;
};

/// Whether `templ` is `target` or contains an instance of it, also through other templates
/// (templates.cpp).
bool templateUses(flecs::entity templ, flecs::entity target);
/// Deletes a template no instance was made from, with what the sync knows of it (templates.cpp).
void dropTemplate(flecs::entity templ);
/// Turns `existing` into `made`, a template read under another name, and drops `made`
/// (template_update.cpp; see updateTemplate()).
void replaceTemplate(flecs::entity existing, flecs::entity made);

/// Calls `visit(member)` for each described member of the struct `type` (none for others).
template <class F>
void eachMember(flecs::entity type, const F& visit) {
  if (const EcsStruct* description = type.try_get<EcsStruct>()) {
    const auto* members = static_cast<const ecs_member_t*>(description->members.array);
    for (std::int32_t i = 0; i < description->members.count; ++i) {
      visit(members[i]);
    }
  }
}

inline constexpr int kTemplateFileVersion = 1;
inline constexpr const char* kTemplateFileHeader = "// PLUM template ";

/// The name a template file uses: "glm::vec4", "SizeRule::Kind" (plum:: left out),
/// "game::Health".
inline std::string cppName(flecs::entity type) {
  const flecs::world world = type.world();
  if (type == world.component<glm::vec2>()) {
    return "glm::vec2";
  }
  if (type == world.component<glm::vec3>()) {
    return "glm::vec3";
  }
  if (type == world.component<glm::vec4>()) {
    return "glm::vec4";
  }
  if (type == world.component<glm::bvec2>()) {
    return "glm::bvec2";
  }
  const std::string path = type.path("::", "").c_str();
  return path.starts_with("plum::") ? path.substr(6) : path;
}
/// glm vectors are written with their values in order, other structs with named fields.
inline bool isVector(flecs::entity type) { return cppName(type).starts_with("glm::"); }

/// Whether template files hold `component`: what an application sets, and what makeButton()
/// marks its entities with (Computed: the Inspector does not edit them).
inline bool isFileComponent(flecs::entity component) {
  const flecs::world world = component.world();
  return componentRole(component) == ComponentRole::Editable || component == world.component<WidgetPart>() ||
         component == world.component<Button>();
}

/// Whether a field of `type` refers to entities (link<> in files); `list`: to several.
inline bool isEntityField(flecs::entity type, bool& list) {
  const flecs::world world = type.world();
  list = type == world.component<std::vector<flecs::entity>>();
  return list || type == world.component<flecs::entity>();
}

}  // namespace plum::detail
