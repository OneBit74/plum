// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <fruit/fruit.h>

#include "plum/platform/window.hpp"
#include "plum/render/color_blending.hpp"
#include "plum/render/renderer.hpp"

namespace plum {

/// Binds IRenderer to the bgfx implementation. Needs an IWindow to attach to.
fruit::Component<fruit::Required<IWindow>, IRenderer> getRendererComponent();

/// The same with a choice of how colors mix, instead of kDefaultColorBlending:
/// `.install(plum::getRendererComponentWith, plum::ColorBlending::Linear)`. It holds for the
/// renderer's lifetime; PLUM_COLOR_BLENDING overrides it.
fruit::Component<fruit::Required<IWindow>, IRenderer> getRendererComponentWith(ColorBlending blending);

}  // namespace plum
