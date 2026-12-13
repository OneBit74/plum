#include "engine/ecs/layout.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/text/text_layout.hpp"
#include "engine/text/utf8.hpp"

namespace engine {
namespace {

int mainAxis(const LayoutContainer& c) { return c.direction == LayoutDirection::Row ? 0 : 1; }

glm::vec2 paddingSize(const LayoutContainer& c) {
  return {c.padding.x + c.padding.z, c.padding.y + c.padding.w};
}

std::vector<flecs::entity> layoutChildren(flecs::entity entity) {
  std::vector<flecs::entity> items;
  entity.children([&](flecs::entity child) {
    if (child.has<LayoutItem>() && !child.has<Hidden>()) {
      items.push_back(child);
    }
  });
  return items;
}

class Layouter {
 public:
  explicit Layouter(const IRenderer& renderer)
      : renderer_(renderer),
        scale_(renderer.contentScale() > 0.0F ? renderer.contentScale() : 1.0F) {}

  // Rounds to whole physical pixels (logical pixels are 1 / scale of a physical one on
  // HiDPI screens), which keeps edges and text sharp.
  [[nodiscard]] glm::vec2 snap(glm::vec2 v) const { return glm::round(v * scale_) / scale_; }

  // Pass 1, bottom-up: the size each entity wants from its content (Fit and Grow
  // basis), or its fixed size.
  glm::vec2 measure(flecs::entity entity) {
    glm::vec2 content = contentSize(entity);
    content_[entity.id()] = content;
    if (const LayoutItem* item = entity.try_get<LayoutItem>()) {
      if (item->width.kind == SizeRule::Kind::Fixed) {
        content.x = item->width.value;
      }
      if (item->height.kind == SizeRule::Kind::Fixed) {
        content.y = item->height.value;
      }
    }
    preferred_[entity.id()] = content;
    return content;
  }

  // Pass 2, top-down: gives `entity` its final size and places its items inside it.
  void arrange(flecs::entity entity, glm::vec2 size) {
    entity.set<LayoutRect>({size});
    const LayoutContainer* container = entity.try_get<LayoutContainer>();
    if (container == nullptr) {
      return;
    }
    // Scroll containers: remember content and viewport, keep the offset in range, and
    // shift the children by it (whole pixels).
    glm::vec2 scrollShift{0.0F};
    if (ScrollContainer* scroll = entity.try_get_mut<ScrollContainer>()) {
      scroll->content = glm::max(content_[entity.id()], size);
      scroll->viewport = size;
      scroll->offset = glm::clamp(scroll->offset, glm::vec2{0.0F}, scroll->maxOffset());
      if (!scroll->horizontal) {
        scroll->offset.x = 0.0F;
      }
      if (!scroll->vertical) {
        scroll->offset.y = 0.0F;
      }
      scroll->target = glm::clamp(scroll->target, glm::vec2{0.0F}, scroll->maxOffset());
      scrollShift = snap(scroll->offset);
      detail::placeScrollbarTracks(entity, *scroll);
    }

    const std::vector<flecs::entity> items = layoutChildren(entity);
    if (items.empty()) {
      return;
    }
    const int along = mainAxis(*container);
    const int across = 1 - along;
    const glm::vec2 inner = glm::max(size - paddingSize(*container), glm::vec2{0.0F});

    // Main axis: basis sizes, then leftover space to the growing items by weight.
    std::vector<glm::vec2> sizes;
    float used = container->gap * static_cast<float>(items.size() - 1);
    float weights = 0.0F;
    for (const flecs::entity item : items) {
      sizes.push_back(preferred_[item.id()]);
      used += sizes.back()[along];
      const SizeRule rule = axisRule(item, along);
      weights += rule.kind == SizeRule::Kind::Grow ? rule.value : 0.0F;
    }
    const float leftover = inner[along] - used;
    if (weights > 0.0F && leftover > 0.0F) {
      for (std::size_t i = 0; i < items.size(); ++i) {
        const SizeRule rule = axisRule(items[i], along);
        if (rule.kind == SizeRule::Kind::Grow) {
          sizes[i][along] += leftover * rule.value / weights;
        }
      }
    }

    // Start position and spacing along the main axis (justify applies when nothing grows).
    float position = 0.0F;
    float spacing = container->gap;
    if (weights == 0.0F && leftover > 0.0F) {
      switch (container->justify) {
        case LayoutJustify::Start:
          break;
        case LayoutJustify::Center:
          position = leftover * 0.5F;
          break;
        case LayoutJustify::End:
          position = leftover;
          break;
        case LayoutJustify::SpaceBetween:
          if (items.size() > 1) {
            spacing += leftover / static_cast<float>(items.size() - 1);
          } else {
            position = 0.0F;
          }
          break;
      }
    }

    const glm::vec2 origin{container->padding.x, container->padding.y};
    for (std::size_t i = 0; i < items.size(); ++i) {
      glm::vec2& itemSize = sizes[i];
      // Cross axis: Grow items and Stretch alignment fill; others keep their size.
      const bool fills = container->align == LayoutAlign::Stretch ||
                         axisRule(items[i], across).kind == SizeRule::Kind::Grow;
      if (fills) {
        itemSize[across] = inner[across];
      }
      float offset = 0.0F;
      const float room = inner[across] - itemSize[across];
      if (container->align == LayoutAlign::Center) {
        offset = room * 0.5F;
      } else if (container->align == LayoutAlign::End) {
        offset = room;
      }

      glm::vec2 topLeft = origin;
      topLeft[along] += position;
      topLeft[across] += offset;
      topLeft = snap(topLeft) - scrollShift;

      Transform2D transform = items[i].has<Transform2D>() ? items[i].get<Transform2D>() : Transform2D{};
      transform.position = topLeft;
      items[i].set<Transform2D>(transform);
      arrange(items[i], itemSize);
      position += itemSize[along] + spacing;
    }
  }

 private:
  static SizeRule axisRule(flecs::entity entity, int axis) {
    const LayoutItem& item = entity.get<LayoutItem>();
    return axis == 0 ? item.width : item.height;
  }

  // What the entity's own content needs: its layout children (for containers), or its
  // text or image. Boxes have no content size of their own.
  glm::vec2 contentSize(flecs::entity entity) {
    glm::vec2 size{0.0F};
    if (const LayoutContainer* container = entity.try_get<LayoutContainer>()) {
      const int along = mainAxis(*container);
      const int across = 1 - along;
      const std::vector<flecs::entity> items = layoutChildren(entity);
      for (const flecs::entity item : items) {
        const glm::vec2 child = measure(item);
        size[along] += child[along];
        size[across] = std::max(size[across], child[across]);
      }
      if (!items.empty()) {
        size[along] += container->gap * static_cast<float>(items.size() - 1);
      }
      size += paddingSize(*container);
    }
    if (const TextVisual* text = entity.try_get<TextVisual>()) {
      if (const auto font = renderer_.font(text->font.id())) {
        const std::u32string codepoints = decodeUtf8(text->text);
        font->ensureGlyphs(codepoints);  // measure with the real glyphs, not .notdef
        const TextMetrics metrics = measureText(font->data(), codepoints, text->size);
        size = glm::max(size, glm::vec2{metrics.width, metrics.height});
      }
    }
    if (const ImageVisual* image = entity.try_get<ImageVisual>()) {
      size = glm::max(size, image->size);
    }
    if (const TextField* field = entity.try_get<TextField>()) {
      // Sized by the placeholder, never by the typed text: a field that follows its text
      // pushes its neighbours around while typing, and since layout runs before input
      // each frame, its scroll would lag one frame behind its width (visible jitter).
      if (const auto font = renderer_.font(field->font.id())) {
        const std::u32string placeholderText = decodeUtf8(field->placeholder);
        font->ensureGlyphs(placeholderText);
        float placeholder = measureText(font->data(), placeholderText, field->size).width;
        if (field->multiline) {
          placeholder = std::min(placeholder, 12.0F * field->size);  // it wraps
        }
        const float rows = field->multiline ? static_cast<float>(std::max(field->rows, 1)) : 1.0F;
        const float height = rows * textFieldLineHeight(*field, font->data());
        size = glm::max(size, glm::vec2{placeholder + 1.0F, height} + (2.0F * field->padding));
      }
    }
    return size;
  }

  const IRenderer& renderer_;
  float scale_;
  std::unordered_map<flecs::entity_t, glm::vec2> preferred_;
  std::unordered_map<flecs::entity_t, glm::vec2> content_;  // before Fixed sizes override
};

}  // namespace

void registerLayoutComponents(flecs::world& world) {
  world.component<LayoutItem>();
  world.component<LayoutContainer>();
  world.component<LayoutRect>();
}

void updateLayout(flecs::entity root, glm::vec2 available, const IRenderer& renderer) {
  ENGINE_ZONE_SCOPED;
  Layouter layouter(renderer);
  glm::vec2 size = layouter.measure(root);
  if (const LayoutItem* item = root.try_get<LayoutItem>()) {
    if (item->width.kind == SizeRule::Kind::Grow) {
      size.x = available.x;
    }
    if (item->height.kind == SizeRule::Kind::Grow) {
      size.y = available.y;
    }
  } else {
    size = available;
  }
  layouter.arrange(root, size);
}

}  // namespace engine
