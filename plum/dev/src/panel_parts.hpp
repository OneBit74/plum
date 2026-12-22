// SPDX-License-Identifier: MPL-2.0
#pragma once

// Small things the Inspector's panels share.

#include <string>
#include <string_view>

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
/// Whether `at` (pixels of the window `panel` is in) is on `panel`, in its own coordinates, and
/// the panel shows.
[[nodiscard]] bool isOnPanel(flecs::entity panel, glm::vec2 at);
/// Brings the tab `key` that `page` is in to the front of its stack.
void showPage(flecs::entity page, std::string_view key);
/// Squares of two shades of the theme's Surface color over `area` cut to `clip`: the
/// backdrop that shows where something drawn over it is translucent.
void drawCheckers(IRenderer& renderer, const Theme& theme, const ClipRect& area, const ClipRect& clip,
                  const EffectiveDrawOrder& order);

/// Whether `part` occurs in `text`, ASCII letters in either case (the filter fields).
[[nodiscard]] bool containsText(std::string_view text, std::string_view part);
/// The row of `tree` (a TreeView) under `at` (window pixels), found in each row's own
/// coordinates; invalid: none.
[[nodiscard]] flecs::entity treeRowAt(flecs::entity tree, glm::vec2 at);

/// A box as a sample of a color (setSwatchColor): grey squares show behind a translucent one.
[[nodiscard]] flecs::entity makeSwatch(flecs::entity parent);
void setSwatchColor(flecs::entity swatch, const glm::vec4& color);
/// The part that shows the color, over the squares.
struct SwatchColor {};
/// Its squares, Hidden behind an opaque color.
struct SwatchSquares {};

}  // namespace plum::dev
