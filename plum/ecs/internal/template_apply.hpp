// SPDX-License-Identifier: MPL-2.0
// Internal: syncing templates apart from one of their instances.
#pragma once

#include <flecs.h>

namespace plum::detail {

/// syncTemplates() without the instance `apart`.
bool syncTemplatesExcept(flecs::world& world, flecs::entity apart);

}  // namespace plum::detail
