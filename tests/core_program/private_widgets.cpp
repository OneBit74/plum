// SPDX-License-Identifier: MPL-2.0
// A library of a program's that links plum_widgets privately (private_program.cpp).
#include "private_widgets.hpp"

#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"

flecs::entity addControl(flecs::entity parent) { return plum::spawn(parent, plum::Slider{.value = 0.5F}); }
