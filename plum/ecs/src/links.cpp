// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/links.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include "plum/core/message.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/theme.hpp"
#include "text_spans.hpp"

namespace plum {
namespace {

struct Piece {
  detail::TextLinkPart part;
  glm::vec4 area;  // x, y, width, height in the text's coordinates
  const std::string* url;
};

bool samePart(const detail::TextLinkPart& a, const detail::TextLinkPart& b) {
  return a.begin == b.begin && a.end == b.end && a.piece == b.piece;
}

void activate(flecs::entity link) {
  const flecs::world world = link.world();
  // Afterwards: handlers may delete what they like, the link's window for one.
  afterEvents(world, [id = link.id(), world = flecs::world{world.c_ptr()}] {
    const flecs::entity self = world.entity(id);
    const Link* target = self.is_alive() ? self.try_get<Link>() : nullptr;
    if (target == nullptr) {
      return;
    }
    LinkOpened event{.url = target->url};
    bubble(self, event);
    if (event.handled) {
      return;
    }
    const detail::UrlOpenerRef* system = world.try_get<detail::UrlOpenerRef>();
    if (system == nullptr || system->opener == nullptr) {
      detail::say(MessageLevel::Warning, "ecs", "link not opened, the UiSystem has no IUrlOpener (setUrlOpener)");
      return;
    }
    system->opener->open(event.url);
  });
}

void placeLinksOf(flecs::entity text) {
  std::vector<Piece> pieces;
  for (const TextSpan& span : text.get<TextVisual>().spans) {
    if (span.url.empty()) {
      continue;
    }
    std::uint32_t count = 0;
    for (const glm::vec4& area : detail::textAreas(text, span.begin, span.end)) {
      pieces.push_back({{span.begin, span.end, count++}, area, &span.url});
    }
  }
  std::vector<flecs::entity> parts;
  text.children([&](flecs::entity child) {
    if (child.has<detail::TextLinkPart>()) {
      parts.push_back(child);
    }
  });
  // A part stays with its link, so that it keeps the focus and a press while the text wraps
  // another way.
  for (const Piece& piece : pieces) {
    const auto kept = std::ranges::find_if(parts, [&piece](flecs::entity e) { return samePart(e.get<detail::TextLinkPart>(), piece.part); });
    flecs::entity part;
    if (kept != parts.end()) {
      part = *kept;
      parts.erase(kept);
    } else {
      part = text.world().entity().child_of(text).add<WidgetPart>().add<Floating>().set<detail::TextLinkPart>(piece.part);
      if (piece.part.piece > 0) {
        part.add<OutOfTabOrder>();
      }
    }
    if (const Link* link = part.try_get<Link>(); link == nullptr || link->url != *piece.url) {
      part.set<Link>({*piece.url});
    }
    const glm::vec2 position{piece.area.x, piece.area.y};
    const glm::vec2 size{piece.area.z, piece.area.w};
    if (const BoxVisual* box = part.try_get<BoxVisual>();
        box == nullptr || box->size != size || part.get<Transform2D>().position != position) {
      part.set<Transform2D>({.position = position});
      part.set<BoxVisual>({.size = size, .color = glm::vec4{0.0F}, .pivot = glm::vec2{0.0F}});
    }
  }
  for (const flecs::entity left : parts) {
    left.destruct();
  }
}

}  // namespace

TextSpan linkSpan(std::uint32_t begin, std::uint32_t end, std::string url) {
  return {.begin = begin, .end = end, .role = ThemeColor::Accent, .underline = true, .url = std::move(url)};
}

void registerLinkComponents(const flecs::world& world) {
  world.component<Link>().add(flecs::With, world.component<Interactive>()).add(flecs::With, world.component<Focusable>());
  world.component<LinkOpened>();
  world.component<detail::TextLinks>().add<MakesParts>();
  world.component<detail::TextLinkPart>();
  world.component<detail::UrlOpenerRef>();
  world.observer<const TextVisual>("TextHasLinks").event(flecs::OnSet).each([](flecs::entity entity, const TextVisual& text) {
    const bool links = std::ranges::any_of(text.spans, [](const TextSpan& span) { return !span.url.empty(); });
    if (links != entity.has<detail::TextLinks>()) {
      links ? entity.add<detail::TextLinks>() : entity.remove<detail::TextLinks>();
    }
  });
  // Without links, or without the text: the parts go. (Deleted with the text itself anyway.)
  world.observer("TextLinksGone").with<detail::TextLinks>().event(flecs::OnRemove).each([](flecs::entity text) {
    text.children([](flecs::entity child) {
      if (child.has<detail::TextLinkPart>()) {
        child.destruct();
      }
    });
  });
}

void detail::placeTextLinks(const flecs::world& world) {
  std::vector<flecs::entity> texts;
  world.each([&](flecs::entity text, detail::TextLinks) { texts.push_back(text); });
  for (const flecs::entity text : texts) {
    if (text.has<TextVisual>()) {
      placeLinksOf(text);
    } else {
      text.remove<detail::TextLinks>();  // and its parts
    }
  }
}

void detail::sendClick(flecs::entity entity, Click& click, flecs::entity last) {
  // Looked for first: handlers may delete any of them.
  flecs::entity link;
  for (flecs::entity e = entity; e.id() != 0 && e.is_alive(); e = e.parent()) {
    if (e.has<Link>()) {
      link = e;
      break;
    }
    if (e == last) {
      break;
    }
  }
  if (!bubble(entity, click, last) && link.id() != 0 && link.is_alive() && link.has<Link>()) {
    activate(link);
  }
}

}  // namespace plum
