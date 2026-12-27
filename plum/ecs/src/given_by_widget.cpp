// SPDX-License-Identifier: MPL-2.0
// What widgets gave the entities of instances: see given_by_widget.hpp.
#include "given_by_widget.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <new>
#include <utility>

namespace plum::detail {
namespace {

bool isNotedFor(flecs::entity entity) {
  const NotesGivenOn* on = entity.world().try_get<NotesGivenOn>();
  return on != nullptr && on->component != 0 && entity.has(on->component);
}

// A copy of a component's value that outlives the world's knowledge of its type: components
// go in no certain order when a world ends.
std::shared_ptr<void> copyOf(const ecs_type_info_t& type, const void* value) {
  const auto size = static_cast<std::size_t>(type.size);
  const auto alignment = std::align_val_t{static_cast<std::size_t>(type.alignment)};
  void* const copy = ::operator new(size, alignment);
  if (type.hooks.copy_ctor != nullptr) {
    type.hooks.copy_ctor(copy, value, 1, &type);
  } else {
    std::memcpy(copy, value, size);
  }
  return {copy, [type, alignment](void* held) {
            if (type.hooks.dtor != nullptr) {
              type.hooks.dtor(held, 1, &type);
            }
            ::operator delete(held, alignment);
          }};
}

std::vector<flecs::entity_t> componentsOf(flecs::entity entity) {
  std::vector<flecs::entity_t> components;
  entity.each([&](flecs::id id) {
    if (!id.is_pair()) {
      components.push_back(id.raw_id());
    }
  });
  return components;  // ascending, as flecs keeps them
}

GivenByWidgets givenTo(flecs::entity entity) {
  const GivenByWidgets* now = entity.try_get<GivenByWidgets>();
  return now != nullptr ? *now : GivenByWidgets{};
}

}  // namespace

const GivenByWidgets::Given* GivenByWidgets::find(flecs::entity_t component) const {
  const auto at = std::ranges::find(given, component, &Given::component);
  return at != given.end() ? &*at : nullptr;
}

NoteGiven::NoteGiven(flecs::entity entity, flecs::entity_t by) : by_(by) {
  if (isNotedFor(entity)) {
    entity_ = entity;
    before_ = componentsOf(entity);
  }
}

NoteGiven::~NoteGiven() {
  if (!entity_.is_valid() || !entity_.is_alive()) {
    return;
  }
  const auto counts = entity_.world().get<NotesGivenOn>().counts;
  GivenByWidgets noted = givenTo(entity_);
  const std::size_t known = noted.given.size();
  for (const flecs::entity_t component : componentsOf(entity_)) {
    const flecs::entity kind{entity_.world(), component};
    if (std::ranges::contains(before_, component) || noted.find(component) != nullptr ||
        !counts(kind)) {
      continue;
    }
    const ecs_type_info_t* type = ecs_get_type_info(entity_.world(), component);
    const void* value = type != nullptr && type->size > 0 ? ecs_get_id(entity_.world(), entity_, component) : nullptr;
    noted.given.push_back({.component = component, .added = true, .by = by_, .value = value != nullptr ? copyOf(*type, value) : nullptr});
  }
  if (noted.given.size() != known) {
    entity_.set<GivenByWidgets>(std::move(noted));
  }
}

void noteGiven(flecs::entity entity, flecs::entity_t by,
               std::initializer_list<std::pair<flecs::entity_t, const void*>> components) {
  const flecs::world world = entity.world().get_world();
  if (!world.has<NotesGivenOn>()) {
    return;
  }
  GivenByWidgets noted = givenTo(entity);
  for (const auto& [component, value] : components) {
    const ecs_type_info_t* type = ecs_get_type_info(world, component);
    if (type != nullptr && noted.find(component) == nullptr) {
      noted.given.push_back({.component = component, .added = true, .by = by, .value = copyOf(*type, value)});
    }
  }
  entity.set<GivenByWidgets>(std::move(noted));
}

void noteKept(flecs::entity entity, flecs::entity_t component, std::initializer_list<std::string_view> keeps) {
  if (!isNotedFor(entity)) {
    return;
  }
  GivenByWidgets noted = givenTo(entity);
  auto at = std::ranges::find(noted.given, component, &GivenByWidgets::Given::component);
  if (at != noted.given.end() && (at->keepsAll || (keeps.size() > 0 && std::ranges::equal(at->keeps, keeps)))) {
    return;
  }
  if (at == noted.given.end()) {
    at = noted.given.insert(at, {.component = component});
  }
  at->keeps = keeps;
  at->keepsAll = keeps.size() == 0;
  entity.set<GivenByWidgets>(std::move(noted));
}

}  // namespace plum::detail
