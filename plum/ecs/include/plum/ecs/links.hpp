// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <string>

#include <flecs.h>

#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/platform/url_opener.hpp"

namespace plum {

/// Makes an entity a link: a click, Enter or Space on it opens `url`. It becomes Interactive
/// and Focusable, shows the hand pointer (unless it has a PointerCursor) and is a link for
/// screen readers. A Click handler that sets `handled` keeps it from opening. For words inside a text see TextSpan::url.
struct Link {
  std::string url{};
};

/// Event on a link that was activated; bubbles, so a text or a window hears of all its links
/// (after the frame's other events). Unless a handler sets `handled`, the UiSystem's IUrlOpener
/// opens the address: handle links to places inside the program, or to ask first.
struct LinkOpened {
  std::string url;
  bool handled{false};
};

/// A span over the bytes [begin, end) that links to `url` and looks like it: underlined, in the
/// theme's accent color.
[[nodiscard]] TextSpan linkSpan(std::uint32_t begin, std::uint32_t end, std::string url);

void registerLinkComponents(const flecs::world& world);

namespace detail {

/// On a text some of whose spans have a url: the engine keeps a TextLinkPart for each.
struct TextLinks {};
/// One of the areas over a text's link (more than one where the link wraps): a Link itself.
struct TextLinkPart {
  std::uint32_t begin{};
  std::uint32_t end{};
  std::uint32_t piece{};  // only the first is a Tab stop and there for screen readers
};
/// What opens addresses (a world singleton, see UiSystem::setUrlOpener).
struct UrlOpenerRef {
  IUrlOpener* opener{nullptr};
};

/// Puts the parts of all texts with links over their words. After layout, before the world
/// transforms.
void placeTextLinks(const flecs::world& world);

/// The user's click on `entity`, by whatever device: bubbles (up to `last`, as bubble() does),
/// then the innermost link around it is used, unless a handler set `handled`. Not an observer of
/// the world's Clicks: flecs crashes when observers for an event are made while such a one runs
/// (HANDOFF.md, "Event handlers and flecs").
void sendClick(flecs::entity entity, Click& click, flecs::entity last = {});

}  // namespace detail
}  // namespace plum
