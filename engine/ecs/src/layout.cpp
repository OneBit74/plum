#include "engine/ecs/layout.hpp"

#include <algorithm>
#include <cstring>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <vector>

#include "engine/core/profiling.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/text/text_layout.hpp"
#include "engine/text/utf8.hpp"

namespace engine {
namespace detail {
void registerLayoutCache(flecs::world& world);  // layout_cache.cpp
}  // namespace detail
namespace {

int mainAxis(const LayoutContainer& c) { return c.direction == LayoutDirection::Row ? 0 : 1; }

glm::vec2 paddingSize(const LayoutContainer& c) {
  return {c.padding.x + c.padding.z, c.padding.y + c.padding.w};
}

std::vector<flecs::entity> layoutChildren(flecs::entity entity) {
  std::vector<flecs::entity> items;
  entity.children([&](flecs::entity child) {
    if (isLayoutItem(child)) {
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
  // Also records the minimum and maximum size per axis.
  glm::vec2 measure(flecs::entity entity) {
    glm::vec2 content = contentSize(entity);
    content_[entity.id()] = content;
    glm::vec2 minimum = autoMinimum_[entity.id()];
    glm::vec2 maximum{std::numeric_limits<float>::infinity()};
    if (const LayoutItem* item = entity.try_get<LayoutItem>()) {
      for (int axis = 0; axis < 2; ++axis) {
        if (item->minSize[axis] >= 0.0F) {
          minimum[axis] = item->minSize[axis];
        }
        maximum[axis] = std::max(item->maxSize[axis], minimum[axis]);  // the minimum wins
        const SizeRule rule = axis == 0 ? item->width : item->height;
        if (rule.kind == SizeRule::Kind::Fixed) {
          content[axis] = rule.value;
          if (item->minSize[axis] < 0.0F) {
            // Fixed sizes do not shrink, and grow to what the content needs when it needs
            // more (like CSS's automatic minimum); an explicit minSize decides instead.
            minimum[axis] = std::max(rule.value, minimum[axis]);
            content[axis] = minimum[axis];
          }
        }
      }
      if (item->shrink <= 0.0F) {
        minimum = glm::max(minimum, glm::min(content, maximum));
      }
    }
    minimum = glm::min(minimum, maximum);
    content = glm::clamp(content, minimum, maximum);
    preferred_[entity.id()] = content;
    minimum_[entity.id()] = minimum;
    maximum_[entity.id()] = maximum;
    return content;
  }

  /// Whether the last measure saw wrapping text (whose height depends on its width).
  [[nodiscard]] bool hasWrappingText() const { return hasWrappingText_; }

  /// Prepares a second measure: wrapping text keeps the widths the last arrange gave it.
  void remeasureWithArrangedWidths() {
    preferred_.clear();
    content_.clear();
    minimum_.clear();
    maximum_.clear();
    autoMinimum_.clear();
    hasWrappingText_ = false;
  }

  // Pass 2, top-down: gives `entity` its final size and places its items inside it.
  void arrange(flecs::entity entity, glm::vec2 size) {
    entity.set<LayoutRect>({size, autoMinimum_[entity.id()]});
    if (const TextVisual* text = entity.try_get<TextVisual>(); text != nullptr && text->wrap) {
      assignedWidth_[entity.id()] = size.x;
    }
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

    // Main axis: basis sizes, then leftover space to the growing items by weight, or
    // missing space taken from the shrinkable ones (both within their min/max).
    std::vector<glm::vec2> sizes;
    for (const flecs::entity item : items) {
      sizes.push_back(preferred_[item.id()]);
    }
    resolveMainAxis(items, along, inner[along] - (container->gap * static_cast<float>(items.size() - 1)), sizes);
    float used = container->gap * static_cast<float>(items.size() - 1);
    for (const glm::vec2& s : sizes) {
      used += s[along];
    }
    const float leftover = inner[along] - used;

    // Start position and spacing along the main axis (justify spends what is left).
    float position = 0.0F;
    float spacing = container->gap;
    if (leftover > 0.01F) {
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
      // A fixed size across is kept even under Stretch (like CSS's definite sizes).
      const SizeRule acrossRule = axisRule(items[i], across);
      const bool fills = (container->align == LayoutAlign::Stretch && acrossRule.kind != SizeRule::Kind::Fixed) ||
                         acrossRule.kind == SizeRule::Kind::Grow;
      const glm::vec2 minimum = minimum_[items[i].id()];
      const glm::vec2 maximum = maximum_[items[i].id()];
      if (fills) {
        itemSize[across] = std::clamp(inner[across], minimum[across], maximum[across]);
      } else if (itemSize[across] > inner[across]) {
        itemSize[across] = std::max(inner[across], minimum[across]);  // narrowed to fit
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

      // An item being dragged keeps its slot, but the drag decides where it is drawn.
      if (!items[i].has<BeingDragged>()) {
        Transform2D transform = items[i].has<Transform2D>() ? items[i].get<Transform2D>() : Transform2D{};
        transform.position = topLeft;
        items[i].set<Transform2D>(transform);
      }
      arrange(items[i], itemSize);
      position += itemSize[along] + spacing;
    }
  }

 private:
  // Flexible lengths along the main axis: grow into `space` by weight up to each item's
  // maximum, or shrink by shrink x basis down to each minimum. Items that hit a limit are
  // frozen and the rest is shared again.
  void resolveMainAxis(const std::vector<flecs::entity>& items, int along, float space,
                       std::vector<glm::vec2>& sizes) {
    const std::size_t n = items.size();
    float basis = 0.0F;
    for (const glm::vec2& s : sizes) {
      basis += s[along];
    }
    const bool growing = space > basis;
    std::vector<float> factor(n, 0.0F);
    for (std::size_t i = 0; i < n; ++i) {
      const LayoutItem& item = layoutItemOf(items[i]);
      const SizeRule rule = axisRule(items[i], along);
      if (growing) {
        factor[i] = rule.kind == SizeRule::Kind::Grow ? rule.value : 0.0F;
      } else {
        factor[i] = std::max(item.shrink, 0.0F) * sizes[i][along];
      }
    }
    std::vector<bool> frozen(n, false);
    std::vector<float> target(n);
    for (std::size_t i = 0; i < n; ++i) {
      target[i] = sizes[i][along];
      frozen[i] = factor[i] <= 0.0F;
    }
    for (std::size_t round = 0; round <= n; ++round) {
      float fixedPart = 0.0F;
      float flexBasis = 0.0F;
      float total = 0.0F;
      for (std::size_t i = 0; i < n; ++i) {
        if (frozen[i]) {
          fixedPart += target[i];
        } else {
          flexBasis += sizes[i][along];
          total += factor[i];
        }
      }
      if (total <= 0.0F) {
        break;
      }
      const float free = space - fixedPart - flexBasis;  // > 0 grow, < 0 shrink
      bool clamped = false;
      for (std::size_t i = 0; i < n; ++i) {
        if (frozen[i]) {
          continue;
        }
        const float wanted = sizes[i][along] + (free * factor[i] / total);
        const float lo = minimum_[items[i].id()][along];
        const float hi = maximum_[items[i].id()][along];
        target[i] = std::clamp(wanted, lo, hi);
        if (target[i] != wanted) {
          frozen[i] = true;
          clamped = true;
        }
      }
      if (!clamped) {
        break;
      }
    }
    for (std::size_t i = 0; i < n; ++i) {
      sizes[i][along] = target[i];
    }
  }

  static SizeRule axisRule(flecs::entity entity, int axis) {
    const LayoutItem& item = layoutItemOf(entity);
    return axis == 0 ? item.width : item.height;
  }

  // What the entity's own content needs: its layout children (for containers), or its
  // text or image. Boxes have no content size of their own.
  // Records the automatic minimum (see LayoutItem::minSize) in autoMinimum_.
  glm::vec2 contentSize(flecs::entity entity) {
    glm::vec2 size{0.0F};
    glm::vec2 minimum{0.0F};
    if (const LayoutContainer* container = entity.try_get<LayoutContainer>()) {
      const int along = mainAxis(*container);
      const int across = 1 - along;
      const std::vector<flecs::entity> items = layoutChildren(entity);
      for (const flecs::entity item : items) {
        const glm::vec2 child = measure(item);
        size[along] += child[along];
        size[across] = std::max(size[across], child[across]);
        const glm::vec2 childMin = minimum_[item.id()];
        minimum[along] += childMin[along];
        minimum[across] = std::max(minimum[across], childMin[across]);
      }
      if (!items.empty()) {
        const float gaps = container->gap * static_cast<float>(items.size() - 1);
        size[along] += gaps;
        minimum[along] += gaps;
      }
      size += paddingSize(*container);
      minimum += paddingSize(*container);
      if (const ScrollContainer* scroll = entity.try_get<ScrollContainer>()) {
        // Along a scrolling axis the content scrolls instead of needing room.
        if (scroll->horizontal) {
          minimum.x = paddingSize(*container).x;
        }
        if (scroll->vertical) {
          minimum.y = paddingSize(*container).y;
        }
      }
    }
    if (const TextVisual* text = entity.try_get<TextVisual>()) {
      if (const auto font = renderer_.font(text->font.id())) {
        // Shaped like drawing; builds the glyphs it needs (measures real glyphs, not .notdef).
        const TextMetrics metrics = measureText(*font, text->text, text->size, text->features);
        glm::vec2 natural{metrics.width, metrics.height};
        glm::vec2 smallest = natural;
        if (text->wrap) {
          hasWrappingText_ = true;
          // It can get as narrow as its widest word; with a width from the last arrange
          // pass, its height is that of the wrapped lines.
          smallest.x = widestWord(*font, *text);
          if (const auto hint = assignedWidth_.find(entity.id()); hint != assignedWidth_.end()) {
            const float width = std::max(hint->second, smallest.x);
            const auto lines = wrapLines(*font, text->text, text->size, width, text->features);
            natural = {std::min(width, metrics.width), static_cast<float>(lines.size()) * metrics.lineHeight};
          }
          smallest.y = natural.y;
        }
        size = glm::max(size, natural);
        minimum = glm::max(minimum, smallest);
      }
    }
    if (const ImageVisual* image = entity.try_get<ImageVisual>()) {
      size = glm::max(size, image->size);
      minimum = glm::max(minimum, image->size);
    }
    if (const TextField* field = entity.try_get<TextField>()) {
      // Sized by the placeholder, never by the typed text: a field that follows its text
      // pushes its neighbours around while typing, and since layout runs before input
      // each frame, its scroll would lag one frame behind its width (visible jitter).
      if (const auto font = renderer_.font(field->font.id())) {
        float placeholder = measureText(*font, field->placeholder, field->size, field->features).width;
        if (field->multiline) {
          placeholder = std::min(placeholder, 12.0F * field->size);  // it wraps
        }
        const float rows = field->multiline ? static_cast<float>(std::max(field->rows, 1)) : 1.0F;
        const float height = rows * textFieldLineHeight(*field, font->data());
        size = glm::max(size, glm::vec2{placeholder + 1.0F, height} + (2.0F * field->padding));
        // Text fields scroll their text, so they can get as narrow as one em.
        minimum = glm::max(minimum, glm::vec2{field->size, height} + (2.0F * field->padding));
      }
    }
    autoMinimum_[entity.id()] = glm::min(minimum, size);
    return size;
  }

  const IRenderer& renderer_;
  float scale_;
  std::unordered_map<flecs::entity_t, glm::vec2> preferred_;
  std::unordered_map<flecs::entity_t, glm::vec2> content_;  // before Fixed sizes override
  std::unordered_map<flecs::entity_t, glm::vec2> minimum_;
  std::unordered_map<flecs::entity_t, glm::vec2> maximum_;
  std::unordered_map<flecs::entity_t, glm::vec2> autoMinimum_;
  std::unordered_map<flecs::entity_t, float> assignedWidth_;  // wrapping text, from arrange
  bool hasWrappingText_{false};

  // The widest space-separated word of the text (what wrapping cannot break up).
  static float widestWord(SlugFont& font, const TextVisual& text) {
    float widest = 0.0F;
    std::string_view rest = text.text;
    while (!rest.empty()) {
      const std::size_t end = rest.find_first_of(" \n");
      const std::string_view word = rest.substr(0, end);
      if (!word.empty()) {
        widest = std::max(widest, font.shape(word, text.features)->width * text.size);
      }
      rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
    }
    return widest;
  }
};

}  // namespace

bool isLayoutItem(flecs::entity child) {
  return (child.has<Transform2D>() || child.has<LayoutItem>()) && !child.has<Floating>() && !child.has<Hidden>();
}

const LayoutItem& layoutItemOf(flecs::entity child) {
  static const LayoutItem kDefault{};
  const LayoutItem* item = child.try_get<LayoutItem>();
  return item != nullptr ? *item : kDefault;
}

void registerLayoutComponents(flecs::world& world) {
  world.component<Floating>();
  // A child that becomes Floating after it was laid out must not keep its old rect (it
  // would stay its hit area and its drawn size).
  world.observer("FloatingDropsLayoutRect").with<Floating>().event(flecs::OnAdd).each([](flecs::entity e) {
    e.remove<LayoutRect>();
  });
  world.component<LayoutItem>().add(flecs::With, world.component<Transform2D>());
  world.component<LayoutContainer>().add(flecs::With, world.component<Transform2D>());
  world.component<LayoutRect>();
  detail::registerLayoutCache(world);
}

void updateLayout(flecs::entity root, glm::vec2 available, const IRenderer& renderer) {
  ENGINE_ZONE_SCOPED;
  ENGINE_ZONE_VALUE(root.id());
  if (const char* name = root.name().c_str(); name != nullptr && *name != '\0') {
    ENGINE_ZONE_TEXT(name, std::strlen(name));
  }
  Layouter layouter(renderer);
  const auto pass = [&] {
    glm::vec2 size{};
    {
      ENGINE_ZONE_SCOPED_N("Measure");
      size = layouter.measure(root);
    }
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
    ENGINE_ZONE_SCOPED_N("Arrange");
    layouter.arrange(root, size);
  };
  pass();
  // Wrapping text: its height follows the width the first pass gave it, so measure and
  // arrange once more with those widths.
  if (layouter.hasWrappingText()) {
    ENGINE_ZONE_SCOPED_N("Second pass (wrapping text)");
    layouter.remeasureWithArrangedWidths();
    pass();
  }
}

}  // namespace engine
