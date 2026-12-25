// SPDX-License-Identifier: MIT-0
#pragma once

#include <flecs.h>

namespace tutorial {

/// PLUM's logo, `size` pixels high and wide, as an item of `parent`'s layout. The drawing of
/// logo/icon/plum.svg, made of paths, so it is sharp at any size.
flecs::entity addLogo(flecs::entity parent, float size);

}  // namespace tutorial
