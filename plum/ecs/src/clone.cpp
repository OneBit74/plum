// cloneSubtree: see clone.hpp.
#include "plum/ecs/clone.hpp"

#include "clone_detail.hpp"

#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"

namespace plum {

namespace {

bool isEngineInternal(flecs::entity component) {
  const std::string path = component.path(".", "").c_str();
  if (path.starts_with("flecs.")) {
    return true;  // Observer, OrderedChildren, Disabled, names...: flecs' own
  }
  const std::optional<ComponentRole> role = componentRole(component);
  return role == ComponentRole::Internal || role == ComponentRole::Event;
}

bool isStateTag(flecs::entity component) {
  const flecs::Component* info = component.try_get<flecs::Component>();
  return componentRole(component) == ComponentRole::Computed && (info == nullptr || info->size == 0);
}

}  // namespace

bool detail::isCopiedComponent(flecs::entity component) {
  if (isEngineInternal(component)) {
    return false;
  }
  return !isStateTag(component) || component == component.world().component<WidgetPart>();
}

namespace {

struct Cloner {
  flecs::world world;
  const detail::SubtreeCopy* options;
  std::vector<std::pair<flecs::entity, flecs::entity>> copies;  // source, copy

  flecs::entity copy(flecs::entity source, flecs::entity parent, bool root) {
    const flecs::entity made = world.entity().child_of(parent);
    copies.emplace_back(source, made);
    if (root && options->prefab) {
      made.add(flecs::Prefab);  // before its components: no query or observer sees them
    }
    if (source.has(flecs::OrderedChildren)) {
      made.add(flecs::OrderedChildren);
    }
    bool managed = false;  // a system keeps state on it: its parts are made again
    source.each([&](flecs::id id) {
      if (id.is_pair()) {
        if (id.first() == flecs::ChildOf || id.first() == world.component<EcsIdentifier>()) {
          return;
        }
        const ecs_type_info_t* info = ecs_get_type_info(world, id);
        if (info != nullptr && info->size > 0) {
          ecs_set_id(world, made, id, static_cast<std::size_t>(info->size), ecs_get_id(world, source, id));
        } else {
          ecs_add_id(world, made, id);
        }
        return;
      }
      const flecs::entity component = id.entity();
      managed = managed || component.has<MakesParts>();
      if (!detail::isCopiedComponent(component)) {
        return;
      }
      const ecs_type_info_t* info = ecs_get_type_info(world, id);
      if (info != nullptr && info->size > 0) {
        ecs_set_id(world, made, id, static_cast<std::size_t>(info->size), ecs_get_id(world, source, id));
      } else {
        ecs_add_id(world, made, id);
      }
    });
    if ((!root || options->nameRoot) && source.name().length() > 0 && !parent.lookup(source.name().c_str())) {
      made.set_name(source.name().c_str());
    }
    if (options->copied) {
      options->copied(source, made);
    }
    std::vector<flecs::entity> children;
    source.children([&](flecs::entity child) {
      if (child.has(flecs::Observer) || child.has(flecs::System)) {
        return;  // event handlers: functions, not data
      }
      if (managed && child.has<WidgetPart>()) {
        return;  // made again by its widget or system
      }
      if (options->includeChild && !options->includeChild(child)) {
        return;
      }
      children.push_back(child);
    });
    for (const flecs::entity child : children) {
      copy(child, made, false);
    }
    return made;
  }

  // References inside the subtree point at the copies: described components are written
  // as JSON (entities by their path), the originals' paths replaced by the copies'.
  void remap() {
    std::vector<std::pair<std::string, std::string>> paths;
    for (const auto& [source, made] : copies) {
      paths.emplace_back("\"" + std::string{source.path(".", "").c_str()} + "\"",
                         "\"" + std::string{made.path(".", "").c_str()} + "\"");
    }
    for (const auto& [source, made] : copies) {
      made.each([&](flecs::id id) {
        if (id.is_pair()) {
          return;
        }
        const flecs::entity component = id.entity();
        if (!component.has<EcsStruct>() && !component.has<EcsOpaque>()) {
          return;
        }
        void* value = ecs_get_mut_id(world, made, id);
        char* json = ecs_ptr_to_json(world, component, value);
        if (json == nullptr) {
          return;
        }
        std::string text{json};
        ecs_os_free(json);
        bool changed = false;
        for (const auto& [from, to] : paths) {
          for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
            text.replace(at, from.size(), to);
            changed = true;
          }
        }
        if (!changed) {
          return;
        }
        ecs_value_t parsed = ecs_value_init(world, component, value);  // undescribed members stay
        const char* end = ecs_ptr_from_json(world, component, parsed.ptr, text.c_str(), nullptr);
        if (end != nullptr && *end == '\0') {
          ecs_value_t target{.type = component, .ptr = value};
          ecs_value_copy(world, &target, &parsed);
          made.modified(component);
        }
        ecs_value_fini(world, &parsed);
      });
    }
  }
};

}  // namespace

flecs::entity detail::copySubtree(flecs::entity source, flecs::entity parent, const SubtreeCopy& options) {
  flecs::world world = source.world();
  registerReflection(world);  // roles and descriptions decide what is copied
  Cloner cloner{.world = world, .options = &options, .copies = {}};
  const flecs::entity made = cloner.copy(source, parent, true);
  cloner.remap();
  markLayoutDirty(parent);
  return made;
}

flecs::entity cloneSubtree(flecs::entity source, flecs::entity parent) {
  if (!source.is_valid() || !source.is_alive() || !parent.is_valid() || !parent.is_alive()) {
    return {};
  }
  for (flecs::entity p = parent; p.id() != 0; p = p.parent()) {
    if (p == source) {
      return {};
    }
  }
  return detail::copySubtree(source, parent, {});
}

}  // namespace plum
