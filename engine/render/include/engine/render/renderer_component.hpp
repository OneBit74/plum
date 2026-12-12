#pragma once

#include <fruit/fruit.h>

#include "engine/platform/window.hpp"
#include "engine/render/renderer.hpp"

namespace engine {

/// Binds IRenderer to the bgfx implementation. Needs an IWindow to attach to.
fruit::Component<fruit::Required<IWindow>, IRenderer> getRendererComponent();

}  // namespace engine
