#pragma once

// Small things the Inspector's panels share.

#include <string>

#include <flecs.h>

#include "plum/ecs/scene.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/renderer.hpp"

namespace plum::dev {

/// The text of a TextVisual, marked changed only when it differs.
void setText(flecs::entity label, const std::string& text);
/// Adds or removes Hidden.
void setShown(flecs::entity e, bool shown);
/// Whether `e` shows: alive, and neither it nor anything around it is Hidden (the page of a
/// tab in the background of its stack is).
[[nodiscard]] bool isShown(flecs::entity e);
/// Squares of two shades of the theme's Surface color over `area` cut to `clip`: the
/// backdrop that shows where something drawn over it is translucent.
void drawCheckers(IRenderer& renderer, const Theme& theme, const ClipRect& area, const ClipRect& clip,
                  const EffectiveDrawOrder& order);

}  // namespace plum::dev
