// SPDX-License-Identifier: MIT-0
#pragma once

// All lessons share one world, and a template lives as long as the world. An example that makes
// templates forgets those of its last visit first; their instances went with its page.

#include <initializer_list>

#include <flecs.h>

#include "plum/ecs/templates.hpp"

namespace tutorial {

inline void forgetTemplates(const flecs::world& world, std::initializer_list<const char*> names) {
  for (const char* name : names) {
    if (const flecs::entity old = plum::findTemplate(world, name); old.is_valid()) {
      old.destruct();
    }
  }
}

}  // namespace tutorial
