// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <fruit/fruit.h>

#include "plum/platform/window.hpp"
#include "plum/render/renderer.hpp"

namespace plum {

/// Binds IRenderer to the bgfx implementation. Needs an IWindow to attach to.
fruit::Component<fruit::Required<IWindow>, IRenderer> getRendererComponent();

}  // namespace plum
