#include "engine/ecs/layout.hpp"

#include <algorithm>
#include <cstring>
#include <cmath>
#include <limits>
#include <span>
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

// A run of items on one line: [begin, end).
struct Line {
  std::size_t begin;
  std::size_t end;
};

// Breaks items into lines that fit `space` along the direction (each line takes at least
// one item); without wrapping, everything is one line.
std::vector<Line> breakLines(const std::vector<glm::vec2>& sizes, int along, float space, float gap, bool wrap) {
  std::vector<Line> lines;
  std::size_t begin = 0;
  float used = 0.0F;
  for (std::size_t i = 0; i < sizes.size(); ++i) {
    const float extent = sizes[i][along];
    if (wrap && i > begin && used + gap + extent > space + 0.01F) {
      lines.push_back({begin, i});
      begin = i;
      used = extent;
    } else {
      used += (i > begin ? gap : 0.0F) + extent;
    }
  }
  lines.push_back({begin, sizes.size()});
  return lines;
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

  /// Whether the last measure saw wrapping text or a wrapping container (whose height
  /// depends on its width).
  [[nodiscard]] bool needsSecondPass() const { return needsSecondPass_; }

  /// Prepares a second measure: wrapping text and wrapping containers keep the sizes the
  /// last arrange gave them.
  void remeasureWithArrangedWidths() {
    preferred_.clear();
    content_.clear();
    minimum_.clear();
    maximum_.clear();
    autoMinimum_.clear();
    needsSecondPass_ = false;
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
    if (!container->columns.empty()) {
      arrangeGrid(entity, *container, items, glm::max(size - paddingSize(*container), glm::vec2{0.0F}), scrollShift);
      return;
    }
    const int along = mainAxis(*container);
    const int across = 1 - along;
    const glm::vec2 inner = glm::max(size - paddingSize(*container), glm::vec2{0.0F});
    if (container->wrap) {
      assignedMain_[entity.id()] = inner[along];  // where the second measure breaks lines
    }

    // The items' rules, read once (copies: arranging an item adds its LayoutRect, which
    // can move other entities' components in memory); basis sizes, percentages of the
    // inner size.
    std::vector<LayoutItem> rules;
    std::vector<glm::vec2> sizes;
    rules.reserve(items.size());
    sizes.reserve(items.size());
    for (const flecs::entity item : items) {
      rules.push_back(layoutItemOf(item));
      glm::vec2 s = preferred_[item.id()];
      for (int axis = 0; axis < 2; ++axis) {
        if (const SizeRule rule = axis == 0 ? rules.back().width : rules.back().height;
            rule.kind == SizeRule::Kind::Percent) {
          s[axis] = std::clamp(rule.value * 0.01F * inner[axis], minimum_[item.id()][axis], maximum_[item.id()][axis]);
        }
      }
      sizes.push_back(s);
    }

    const glm::vec2 origin{container->padding.x, container->padding.y};
    float linePosition = 0.0F;  // across, from the first line
    // One line without wrapping (no allocation: this runs for every container).
    const Line single{0, items.size()};
    std::vector<Line> wrapped;
    if (container->wrap) {
      wrapped = breakLines(sizes, along, inner[along], container->gap, true);
    }
    const std::span<const Line> lines = container->wrap ? std::span<const Line>{wrapped} : std::span<const Line>{&single, 1};
    for (const Line& line : lines) {
      const std::size_t count = line.end - line.begin;
      const flecs::entity* lineItems = items.data() + line.begin;
      const LayoutItem* lineRules = rules.data() + line.begin;
      glm::vec2* lineSizes = sizes.data() + line.begin;
      const float gaps = container->gap * static_cast<float>(count - 1);

      // Main axis: leftover space to the growing items by weight, or missing space taken
      // from the shrinkable ones (both within their min/max).
      resolveMainAxis(lineItems, lineRules, lineSizes, count, along, inner[along] - gaps);
      float used = gaps;
      for (std::size_t i = 0; i < count; ++i) {
        used += lineSizes[i][along];
      }
      const float leftover = inner[along] - used;

      // The line's size across: the whole inner size, or with wrapping its largest item.
      float lineCross = inner[across];
      if (container->wrap) {
        lineCross = 0.0F;
        for (std::size_t i = 0; i < count; ++i) {
          const float minimum = minimum_[lineItems[i].id()][across];
          lineCross = std::max(lineCross, std::min(lineSizes[i][across], std::max(inner[across], minimum)));
        }
      }

      // Start position and spacing along the main axis: pushed items take what is left,
      // else justify spends it.
      int pushed = 0;
      for (std::size_t i = 0; i < count; ++i) {
        pushed += lineRules[i].pushToEnd ? 1 : 0;
      }
      float position = 0.0F;
      float spacing = container->gap;
      float pushShare = 0.0F;
      if (leftover > 0.01F && pushed > 0) {
        pushShare = leftover / static_cast<float>(pushed);
      } else if (leftover > 0.01F) {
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
            if (count > 1) {
              spacing += leftover / static_cast<float>(count - 1);
            }
            break;
        }
      }

      for (std::size_t i = 0; i < count; ++i) {
        const flecs::entity item = lineItems[i];
        const LayoutItem& rule = lineRules[i];
        glm::vec2& itemSize = lineSizes[i];
        // Cross axis: Grow items and Stretch alignment fill the line; others keep their
        // size. A fixed or percentage size across is kept even under Stretch (like CSS's
        // definite sizes).
        const SizeRule acrossRule = across == 0 ? rule.width : rule.height;
        const bool definite = acrossRule.kind == SizeRule::Kind::Fixed || acrossRule.kind == SizeRule::Kind::Percent;
        const LayoutAlign align = rule.alignSelf.value_or(container->align);
        const bool fills = (align == LayoutAlign::Stretch && !definite) || acrossRule.kind == SizeRule::Kind::Grow;
        const glm::vec2 minimum = minimum_[item.id()];
        const glm::vec2 maximum = maximum_[item.id()];
        if (fills) {
          itemSize[across] = std::clamp(lineCross, minimum[across], maximum[across]);
        } else if (itemSize[across] > lineCross) {
          itemSize[across] = std::max(lineCross, minimum[across]);  // narrowed to fit
        }
        float offset = 0.0F;
        const float room = lineCross - itemSize[across];
        if (align == LayoutAlign::Center) {
          offset = room * 0.5F;
        } else if (align == LayoutAlign::End) {
          offset = room;
        }
        if (rule.pushToEnd) {
          position += pushShare;
        }

        glm::vec2 topLeft = origin;
        topLeft[along] += position;
        topLeft[across] += linePosition + offset;
        topLeft = snap(topLeft) - scrollShift;

        // An item being dragged keeps its slot, but the drag decides where it is drawn.
        if (!item.has<BeingDragged>()) {
          Transform2D transform = item.has<Transform2D>() ? item.get<Transform2D>() : Transform2D{};
          transform.position = topLeft;
          item.set<Transform2D>(transform);
        }
        arrange(item, itemSize);
        position += itemSize[along] + spacing;
      }
      linePosition += lineCross + container->gap;
    }
  }

 private:
  // What a grid's measure found per column: the widest cell and the widest cell minimum.
  struct GridColumns {
    std::vector<float> widths;
    std::vector<float> minimums;
  };

  // A grid's content size: columns as wide as their widest cell (or their fixed size),
  // rows as tall as their tallest cell, gaps between.
  void measureGrid(flecs::entity entity, const LayoutContainer& container, const std::vector<flecs::entity>& items,
                   glm::vec2& size, glm::vec2& minimum) {
    const std::size_t columns = container.columns.size();
    const std::size_t rows = (items.size() + columns - 1) / columns;
    GridColumns grid{std::vector<float>(columns, 0.0F), std::vector<float>(columns, 0.0F)};
    std::vector<float> heights(rows, 0.0F);
    std::vector<float> rowMinimums(rows, 0.0F);
    for (std::size_t i = 0; i < items.size(); ++i) {
      const glm::vec2 child = measure(items[i]);
      const glm::vec2 childMin = minimum_[items[i].id()];
      const std::size_t c = i % columns;
      const std::size_t r = i / columns;
      grid.widths[c] = std::max(grid.widths[c], child.x);
      grid.minimums[c] = std::max(grid.minimums[c], childMin.x);
      heights[r] = std::max(heights[r], child.y);
      rowMinimums[r] = std::max(rowMinimums[r], childMin.y);
    }
    for (std::size_t c = 0; c < columns; ++c) {
      if (container.columns[c].kind == SizeRule::Kind::Fixed) {
        grid.widths[c] = container.columns[c].value;
        grid.minimums[c] = container.columns[c].value;
      }
    }
    const float columnGaps = container.gap * static_cast<float>(columns - 1);
    const float rowGaps = rows > 0 ? container.gap * static_cast<float>(rows - 1) : 0.0F;
    size = {columnGaps, rowGaps};
    minimum = {columnGaps, rowGaps};
    for (std::size_t c = 0; c < columns; ++c) {
      size.x += grid.widths[c];
      minimum.x += grid.minimums[c];
    }
    for (std::size_t r = 0; r < rows; ++r) {
      size.y += heights[r];
      minimum.y += rowMinimums[r];
    }
    gridColumns_[entity.id()] = std::move(grid);
  }

  // Column widths in `width` (gaps excluded): basis by rule, then the leftover to grow
  // columns by weight, or missing room taken from fit, grow and percent columns in
  // proportion to their basis, each down to its minimum.
  static std::vector<float> resolveColumns(const std::vector<SizeRule>& rules, const GridColumns& grid, float width) {
    const std::size_t n = rules.size();
    std::vector<float> widths(n);
    float used = 0.0F;
    for (std::size_t c = 0; c < n; ++c) {
      widths[c] = rules[c].kind == SizeRule::Kind::Percent ? std::max(rules[c].value * 0.01F * width, grid.minimums[c])
                                                           : grid.widths[c];
      used += widths[c];
    }
    if (width > used) {
      float weights = 0.0F;
      for (const SizeRule& rule : rules) {
        weights += rule.kind == SizeRule::Kind::Grow ? rule.value : 0.0F;
      }
      for (std::size_t c = 0; c < n && weights > 0.0F; ++c) {
        if (rules[c].kind == SizeRule::Kind::Grow) {
          widths[c] += (width - used) * rules[c].value / weights;
        }
      }
      return widths;
    }
    std::vector<bool> frozen(n);
    for (std::size_t c = 0; c < n; ++c) {
      frozen[c] = rules[c].kind == SizeRule::Kind::Fixed || widths[c] <= grid.minimums[c];
    }
    for (std::size_t round = 0; round <= n; ++round) {
      float total = 0.0F;
      float sum = 0.0F;
      for (std::size_t c = 0; c < n; ++c) {
        sum += widths[c];
        total += frozen[c] ? 0.0F : widths[c];
      }
      const float missing = sum - width;
      if (missing <= 0.01F || total <= 0.0F) {
        break;
      }
      const float factor = missing / total;
      for (std::size_t c = 0; c < n; ++c) {
        if (!frozen[c]) {
          widths[c] -= widths[c] * factor;
          if (widths[c] <= grid.minimums[c]) {
            widths[c] = grid.minimums[c];
            frozen[c] = true;
          }
        }
      }
    }
    return widths;
  }

  void arrangeGrid(flecs::entity entity, const LayoutContainer& container, const std::vector<flecs::entity>& items,
                   glm::vec2 inner, glm::vec2 scrollShift) {
    const std::size_t columns = container.columns.size();
    const std::size_t rows = (items.size() + columns - 1) / columns;
    const float columnGaps = container.gap * static_cast<float>(columns - 1);
    const std::vector<float> widths =
        resolveColumns(container.columns, gridColumns_[entity.id()], std::max(inner.x - columnGaps, 0.0F));

    // Cell sizes: widths by column; heights by rule, Stretch and Grow fill the row.
    std::vector<glm::vec2> sizes;
    std::vector<float> heights(rows, 0.0F);
    for (std::size_t i = 0; i < items.size(); ++i) {
      const flecs::entity item = items[i];
      const float cellWidth = widths[i % columns];
      const glm::vec2 minimum = minimum_[item.id()];
      const glm::vec2 maximum = maximum_[item.id()];
      glm::vec2 s = preferred_[item.id()];
      const SizeRule width = axisRule(item, 0);
      const SizeRule height = axisRule(item, 1);
      const LayoutAlign align = layoutItemOf(item).alignSelf.value_or(container.align);
      if (width.kind == SizeRule::Kind::Percent) {
        s.x = std::clamp(width.value * 0.01F * cellWidth, minimum.x, maximum.x);
      }
      const bool definiteWidth = width.kind == SizeRule::Kind::Fixed || width.kind == SizeRule::Kind::Percent;
      if (width.kind == SizeRule::Kind::Grow || (align == LayoutAlign::Stretch && !definiteWidth)) {
        s.x = std::clamp(cellWidth, minimum.x, maximum.x);
      } else if (s.x > cellWidth) {
        s.x = std::max(cellWidth, minimum.x);  // narrowed to its cell
      }
      if (height.kind == SizeRule::Kind::Percent) {
        s.y = std::clamp(height.value * 0.01F * inner.y, minimum.y, maximum.y);
      }
      sizes.push_back(s);
      heights[i / columns] = std::max(heights[i / columns], s.y);
    }

    const glm::vec2 origin{container.padding.x, container.padding.y};
    float y = 0.0F;
    for (std::size_t r = 0; r < rows; ++r) {
      float x = 0.0F;
      for (std::size_t c = 0; c < columns && (r * columns) + c < items.size(); ++c) {
        const std::size_t i = (r * columns) + c;
        const flecs::entity item = items[i];
        glm::vec2 itemSize = sizes[i];
        const SizeRule height = axisRule(item, 1);
        const LayoutAlign align = layoutItemOf(item).alignSelf.value_or(container.align);
        const bool definiteHeight = height.kind == SizeRule::Kind::Fixed || height.kind == SizeRule::Kind::Percent;
        if (height.kind == SizeRule::Kind::Grow || (align == LayoutAlign::Stretch && !definiteHeight)) {
          itemSize.y = std::clamp(heights[r], minimum_[item.id()].y, maximum_[item.id()].y);
        }
        glm::vec2 offset{0.0F};
        const glm::vec2 room{widths[c] - itemSize.x, heights[r] - itemSize.y};
        if (container.justify == LayoutJustify::Center) {
          offset.x = room.x * 0.5F;
        } else if (container.justify == LayoutJustify::End) {
          offset.x = room.x;
        }
        if (align == LayoutAlign::Center) {
          offset.y = room.y * 0.5F;
        } else if (align == LayoutAlign::End) {
          offset.y = room.y;
        }
        const glm::vec2 topLeft = snap(origin + glm::vec2{x, y} + offset) - scrollShift;
        if (!item.has<BeingDragged>()) {
          Transform2D transform = item.has<Transform2D>() ? item.get<Transform2D>() : Transform2D{};
          transform.position = topLeft;
          item.set<Transform2D>(transform);
        }
        arrange(item, itemSize);
        x += widths[c] + container.gap;
      }
      y += heights[r] + container.gap;
    }
  }

  // Flexible lengths along the main axis: grow into `space` by weight up to each item's
  // maximum, or shrink by shrink x basis down to each minimum. Items that hit a limit are
  // frozen and the rest is shared again.
  void resolveMainAxis(const flecs::entity* items, const LayoutItem* rules, glm::vec2* sizes, std::size_t n, int along,
                       float space) {
    float basis = 0.0F;
    for (std::size_t i = 0; i < n; ++i) {
      basis += sizes[i][along];
    }
    const bool growing = space > basis;
    std::vector<float> factor(n, 0.0F);
    for (std::size_t i = 0; i < n; ++i) {
      const LayoutItem& item = rules[i];
      const SizeRule rule = along == 0 ? item.width : item.height;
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
      std::vector<glm::vec2> sizes;
      if (!container->columns.empty()) {
        measureGrid(entity, *container, items, size, minimum);
      }
      for (const flecs::entity item : container->columns.empty() ? items : std::vector<flecs::entity>{}) {
        const glm::vec2 child = measure(item);
        sizes.push_back(child);
        size[along] += child[along];
        size[across] = std::max(size[across], child[across]);
        const glm::vec2 childMin = minimum_[item.id()];
        if (container->wrap) {
          // Each item can take a line of its own.
          minimum[along] = std::max(minimum[along], childMin[along]);
        } else {
          minimum[along] += childMin[along];
        }
        minimum[across] = std::max(minimum[across], childMin[across]);
      }
      if (!items.empty() && container->columns.empty()) {
        const float gaps = container->gap * static_cast<float>(items.size() - 1);
        size[along] += gaps;
        if (!container->wrap) {
          minimum[along] += gaps;
        }
      }
      if (container->wrap && container->columns.empty()) {
        needsSecondPass_ = true;  // its size across depends on the size along
        if (const auto hint = assignedMain_.find(entity.id()); hint != assignedMain_.end() && !items.empty()) {
          // Broken into lines at the size the last arrange gave it.
          for (std::size_t i = 0; i < items.size(); ++i) {
            if (const SizeRule rule = axisRule(items[i], along); rule.kind == SizeRule::Kind::Percent) {
              const glm::vec2 lo = minimum_[items[i].id()];
              const glm::vec2 hi = maximum_[items[i].id()];
              sizes[i][along] = std::clamp(rule.value * 0.01F * hint->second, lo[along], hi[along]);
            }
          }
          size = glm::vec2{0.0F};
          const std::vector<Line> lines = breakLines(sizes, along, hint->second, container->gap, true);
          for (const Line& line : lines) {
            float extent = container->gap * static_cast<float>(line.end - line.begin - 1);
            float cross = 0.0F;
            for (std::size_t i = line.begin; i < line.end; ++i) {
              extent += sizes[i][along];
              cross = std::max(cross, sizes[i][across]);
            }
            size[along] = std::max(size[along], extent);
            size[across] += cross;
          }
          size[across] += container->gap * static_cast<float>(lines.size() - 1);
          minimum[across] = std::max(minimum[across], size[across]);
        }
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
          needsSecondPass_ = true;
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
  std::unordered_map<flecs::entity_t, float> assignedMain_;   // wrapping containers: inner size along
  std::unordered_map<flecs::entity_t, GridColumns> gridColumns_;  // grids: from measure, for arrange
  bool needsSecondPass_{false};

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
      for (int axis = 0; axis < 2; ++axis) {
        const SizeRule rule = axis == 0 ? item->width : item->height;
        if (rule.kind == SizeRule::Kind::Grow) {
          size[axis] = available[axis];
        } else if (rule.kind == SizeRule::Kind::Percent) {
          size[axis] = rule.value * 0.01F * available[axis];
        }
      }
    } else {
      size = available;
    }
    ENGINE_ZONE_SCOPED_N("Arrange");
    layouter.arrange(root, size);
  };
  pass();
  // Wrapping text and containers: their height follows the width the first pass gave
  // them, so measure and arrange once more with those widths.
  if (layouter.needsSecondPass()) {
    ENGINE_ZONE_SCOPED_N("Second pass (wrapping)");
    layouter.remeasureWithArrangedWidths();
    pass();
  }
}

}  // namespace engine
