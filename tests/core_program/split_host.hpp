// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <flecs.h>

/// A frame by a UiSystem made here, where only the core is known, with what `build` adds.
void runFrame(flecs::world& world, flecs::entity root, void (*build)(flecs::entity root));
