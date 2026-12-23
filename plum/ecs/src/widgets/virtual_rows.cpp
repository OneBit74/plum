// SPDX-License-Identifier: MPL-2.0
// Rows only for what a scroll container shows (virtual_rows.hpp): the slots in view, their
// height, the spacers for the rest.
#include "virtual_rows.hpp"

#include <algorithm>
#include <cmath>

#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scroll.hpp"

namespace plum::detail {
namespace {

// The part of the container the nearest vertical scroll container around it shows, as a span of
// y in the container's own coordinates; nullopt outside one (or before it is laid out). Layout
// writes children's positions shifted by the scroll offset, so the sum of positions up to
// the scroll container is where the container is in its view.
std::optional<glm::vec2> viewedSpan(flecs::entity container) {
  float y = 0.0F;
  for (flecs::entity e = container; e.is_valid() && e.id() != 0; e = e.parent()) {
    if (e != container) {
      if (const ScrollContainer* scroll = e.try_get<ScrollContainer>(); scroll != nullptr && scroll->vertical) {
        if (scroll->viewport.y <= 0.0F) {
          return std::nullopt;
        }
        return glm::vec2{-y, scroll->viewport.y - y};
      }
    }
    const Transform2D* transform = e.try_get<Transform2D>();
    if (transform == nullptr) {
      return std::nullopt;
    }
    y += transform->position.y;
  }
  return std::nullopt;
}

flecs::entity makeSpacer(flecs::entity container) {
  return container.world()
      .entity()
      .child_of(container)
      .add<WidgetPart>()
      .add<RowSpacer>()
      .set<Transform2D>({})
      .set<LayoutItem>({SizeRule::fixed(0.0F), SizeRule::fixed(0.0F)});
}

}  // namespace

SlotRange slotsInView(flecs::entity container, float rowHeight) {
  const std::optional<glm::vec2> span = viewedSpan(container);
  if (!span) {
    return {};
  }
  if (rowHeight <= 0.0F) {
    return {.first = 0, .end = static_cast<std::ptrdiff_t>(kFirstRows)};
  }
  const LayoutContainer* layout = container.try_get<LayoutContainer>();
  const float top = layout != nullptr ? layout->padding.y : 0.0F;
  const float pitch = rowHeight + (layout != nullptr ? layout->gap : 0.0F);
  const auto first = static_cast<std::ptrdiff_t>(std::floor((span->x - top) / pitch)) - kOverscanRows;
  const auto end = static_cast<std::ptrdiff_t>(std::ceil((span->y - top) / pitch)) + kOverscanRows;
  return {.first = std::max(first, std::ptrdiff_t{0}), .end = std::max(end, std::ptrdiff_t{0})};
}

float measuredRowHeight(std::span<const flecs::entity> rows) {
  for (const flecs::entity row : rows) {
    if (const LayoutRect* rect = row.try_get<LayoutRect>(); rect != nullptr && rect->size.y > 0.0F) {
      return rect->size.y;
    }
  }
  return 0.0F;
}

flecs::entity childWithFocus(flecs::entity container) {
  flecs::entity found;
  container.world().query_builder().with<Focused>().build().each([&](flecs::entity focused) {
    for (flecs::entity e = focused; !found.is_valid() && e.id() != 0; e = e.parent()) {
      if (e.parent() == container) {
        found = e;
      }
    }
  });
  return found;
}

void placeVirtualRows(flecs::entity container, const VirtualRows& made) { placeRows(container, made.children, made.removed); }

SpacerRun::SpacerRun(flecs::entity container, float rowHeight, float gap)
    : container_(container), rowHeight_(rowHeight), gap_(gap) {
  container.children([this](flecs::entity child) {
    if (child.has<RowSpacer>()) {
      spacers_.push_back(child);
    }
  });
}

void SpacerRun::close(std::vector<flecs::entity>& children) {
  if (skipped_ == 0) {
    return;
  }
  if (used_ == spacers_.size()) {
    spacers_.push_back(makeSpacer(container_));
  }
  const flecs::entity spacer = spacers_[used_++];
  const float height = (static_cast<float>(skipped_) * rowHeight_) + (static_cast<float>(skipped_ - 1) * gap_);
  if (spacer.get<LayoutItem>().height.value != height) {
    spacer.ensure<LayoutItem>().height = SizeRule::fixed(height);
    spacer.modified<LayoutItem>();
    markLayoutDirty(spacer);
  }
  children.push_back(spacer);
  skipped_ = 0;
}

}  // namespace plum::detail
