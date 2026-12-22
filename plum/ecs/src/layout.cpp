#include "plum/ecs/layout.hpp"

#include <algorithm>
#include <cstring>
#include <cmath>
#include <limits>
#include <span>
#include <vector>

#include "plum/core/profiling.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/text/text_layout.hpp"
#include "plum/text/utf8.hpp"
#include "layout_store.hpp"

namespace plum {
namespace detail {
void registerLayoutCache(flecs::world& world);  // layout_cache.cpp
}  // namespace detail
namespace {

using detail::GridColumns;
using detail::LayoutNode;
using detail::LayoutStore;
using detail::MeasuredSizes;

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
  Layouter(const IRenderer& renderer, LayoutStore& store)
      : store_(store),
        renderer_(renderer),
        scale_(renderer.contentScale() > 0.0F ? renderer.contentScale() : 1.0F) {}

  // Rounds to whole physical pixels (logical pixels are 1 / scale of a physical one on
  // HiDPI screens), which keeps edges and text sharp.
  [[nodiscard]] glm::vec2 snap(glm::vec2 v) const { return glm::round(v * scale_) / scale_; }

  // Pass 1, bottom-up: the size each entity wants from its content (Fit and Grow
  // basis), or its fixed size.
  // Also records the minimum and maximum size per axis. Sizes kept from an earlier layout
  // are reused (whatever they depend on would have invalidated them).
  glm::vec2 measure(flecs::entity entity) {
    LayoutNode& node = store_.node(entity.id());
    const bool usable = !node.transient || node.layout == store_.layout;
    if (pass_ == 0 ? node.measured[0].valid && usable : sizesOf(node).valid) {
      return sizesOf(node).preferred;
    }
    if (pass_ == 0) {
      node.invalidate();
      node.wraps = node.transient = false;
      node.layout = store_.layout;
      ++store_.measured;
    }
    node.arranged = false;
    MeasuredSizes& sizes = node.measured[pass_];
    glm::vec2 content = contentSize(entity, node, sizes);
    sizes.content = content;
    glm::vec2 minimum = sizes.autoMinimum;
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
    sizes.preferred = content;
    sizes.minimum = minimum;
    sizes.maximum = maximum;
    sizes.valid = true;
    return content;
  }

  /// After measure(root), when something wraps: arranges for its widths only (no component
  /// is written), then measures again with them.
  void measureWithArrangedWidths(flecs::entity root, glm::vec2 size) {
    trial_ = true;
    arrange(root, size);
    trial_ = false;
    pass_ = 1;
    measure(root);
  }

  // Pass 2, top-down: gives `entity` its final size and places its items inside it. A
  // subtree whose sizes and own size are those of the last time is already in place.
  void arrange(flecs::entity entity, glm::vec2 size) {
    LayoutNode& node = store_.node(entity.id());
    if (trial_) {
      if (!node.wraps || (node.trialArranged && node.trialSize == size)) {
        return;
      }
      trialPath_.push_back(&node);
      arrangeNow(entity, node, size);
      trialPath_.pop_back();
      node.trialArranged = true;
      node.trialSize = size;
      return;
    }
    if (node.arranged && node.size == size) {
      return;
    }
    ++store_.arranged;
    arrangeNow(entity, node, size);
    node.arranged = true;
    node.size = size;
  }

 private:
  // The sizes the current pass works with: pass 1 has its own only where something wraps.
  [[nodiscard]] const MeasuredSizes& sizesOf(const LayoutNode& node) const {
    return node.measured[node.wraps ? pass_ : 0];
  }
  [[nodiscard]] const MeasuredSizes& sizesOf(flecs::entity entity) { return sizesOf(store_.node(entity.id())); }

  // Trial arrange: the width (or size along) a wrapping entity got. When it is a new one,
  // the sizes measured with the old one no longer hold, here and in all ancestors.
  void assignTrial(float& assigned, float value) {
    if (assigned == value) {
      return;
    }
    assigned = value;
    for (LayoutNode* node : trialPath_) {
      node->measured[1].valid = false;
    }
  }

  // Places an item, unless it is already there. One being dragged keeps its slot, but the
  // drag decides where it is drawn.
  void place(flecs::entity item, glm::vec2 topLeft) const {
    if (trial_ || item.has<BeingDragged>()) {
      return;
    }
    const Transform2D* current = item.try_get<Transform2D>();
    if (current != nullptr && current->position == topLeft) {
      return;
    }
    Transform2D transform = current != nullptr ? *current : Transform2D{};
    transform.position = topLeft;
    item.set<Transform2D>(transform);
  }

  void arrangeNow(flecs::entity entity, LayoutNode& node, glm::vec2 size) {
    if (!trial_) {
      entity.set<LayoutRect>({size, sizesOf(node).autoMinimum});
    } else if (const TextVisual* text = entity.try_get<TextVisual>(); text != nullptr && text->wrap) {
      assignTrial(node.trialWidth, size.x);
    }
    const LayoutContainer* stored = entity.try_get<LayoutContainer>();
    if (stored == nullptr) {
      return;
    }
    // A copy, like the items' rules below: components can move while items are arranged.
    const LayoutContainer copy = *stored;
    const LayoutContainer* const container = &copy;
    // Scroll containers: remember content and viewport, keep the offset in range, and
    // shift the children by it (whole pixels).
    glm::vec2 scrollShift{0.0F};
    if (ScrollContainer* scroll = trial_ ? nullptr : entity.try_get_mut<ScrollContainer>()) {
      scroll->content = glm::max(sizesOf(node).content, size);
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
      arrangeGrid(sizesOf(node), *container, items, glm::max(size - paddingSize(*container), glm::vec2{0.0F}), scrollShift);
      return;
    }
    const int along = mainAxis(*container);
    const int across = 1 - along;
    const glm::vec2 inner = glm::max(size - paddingSize(*container), glm::vec2{0.0F});
    if (container->wrap && trial_) {
      assignTrial(node.trialMain, inner[along]);  // where the second measure breaks lines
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
      glm::vec2 s = sizesOf(item).preferred;
      for (int axis = 0; axis < 2; ++axis) {
        if (const SizeRule rule = axis == 0 ? rules.back().width : rules.back().height;
            rule.kind == SizeRule::Kind::Percent) {
          s[axis] = std::clamp(rule.value * 0.01F * inner[axis], sizesOf(item).minimum[axis], sizesOf(item).maximum[axis]);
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
          const float minimum = sizesOf(lineItems[i]).minimum[across];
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
        const glm::vec2 minimum = sizesOf(item).minimum;
        const glm::vec2 maximum = sizesOf(item).maximum;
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

        place(item, topLeft);
        arrange(item, itemSize);
        position += itemSize[along] + spacing;
      }
      linePosition += lineCross + container->gap;
    }
  }

  // A grid's content size: columns as wide as their widest cell (or their fixed size),
  // rows as tall as their tallest cell, gaps between.
  void measureGrid(LayoutNode& node, MeasuredSizes& sizes, const LayoutContainer& container, const std::vector<flecs::entity>& items,
                   glm::vec2& size, glm::vec2& minimum) {
    const std::size_t columns = container.columns.size();
    const std::size_t rows = (items.size() + columns - 1) / columns;
    GridColumns grid{std::vector<float>(columns, 0.0F), std::vector<float>(columns, 0.0F)};
    std::vector<float> heights(rows, 0.0F);
    std::vector<float> rowMinimums(rows, 0.0F);
    for (std::size_t i = 0; i < items.size(); ++i) {
      const glm::vec2 child = measureItem(node, items[i]);
      const glm::vec2 childMin = sizesOf(items[i]).minimum;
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
    sizes.grid = std::make_unique<GridColumns>(std::move(grid));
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

  void arrangeGrid(const MeasuredSizes& measured, const LayoutContainer& container, const std::vector<flecs::entity>& items,
                   glm::vec2 inner, glm::vec2 scrollShift) {
    const std::size_t columns = container.columns.size();
    const std::size_t rows = (items.size() + columns - 1) / columns;
    const float columnGaps = container.gap * static_cast<float>(columns - 1);
    const std::vector<float> widths =
        resolveColumns(container.columns, *measured.grid, std::max(inner.x - columnGaps, 0.0F));

    // Cell sizes: widths by column; heights by rule, Stretch and Grow fill the row.
    std::vector<glm::vec2> sizes;
    std::vector<float> heights(rows, 0.0F);
    for (std::size_t i = 0; i < items.size(); ++i) {
      const flecs::entity item = items[i];
      const float cellWidth = widths[i % columns];
      const glm::vec2 minimum = sizesOf(item).minimum;
      const glm::vec2 maximum = sizesOf(item).maximum;
      glm::vec2 s = sizesOf(item).preferred;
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
          itemSize.y = std::clamp(heights[r], sizesOf(item).minimum.y, sizesOf(item).maximum.y);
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
        place(item, topLeft);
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
        const float lo = sizesOf(items[i]).minimum[along];
        const float hi = sizesOf(items[i]).maximum[along];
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

  // Measures an item; its container wraps, or is good for this layout only, when it does.
  glm::vec2 measureItem(LayoutNode& container, flecs::entity item) {
    const glm::vec2 size = measure(item);
    if (pass_ == 0) {
      const LayoutNode& node = store_.node(item.id());
      container.wraps = container.wraps || node.wraps;
      container.transient = container.transient || node.transient;
    }
    return size;
  }

  // What the entity's own content needs: its layout children (for containers), or its
  // text or image. Boxes have no content size of their own.
  // Records the automatic minimum (see LayoutItem::minSize) in `sizes`.
  glm::vec2 contentSize(flecs::entity entity, LayoutNode& node, MeasuredSizes& sizes) {
    glm::vec2 size{0.0F};
    glm::vec2 minimum{0.0F};
    if (const LayoutContainer* container = entity.try_get<LayoutContainer>()) {
      const int along = mainAxis(*container);
      const int across = 1 - along;
      const std::vector<flecs::entity> items = layoutChildren(entity);
      std::vector<glm::vec2> extents;
      if (!container->columns.empty()) {
        measureGrid(node, sizes, *container, items, size, minimum);
      }
      for (const flecs::entity item : container->columns.empty() ? items : std::vector<flecs::entity>{}) {
        const glm::vec2 child = measureItem(node, item);
        extents.push_back(child);
        size[along] += child[along];
        size[across] = std::max(size[across], child[across]);
        const glm::vec2 childMin = sizesOf(item).minimum;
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
        node.wraps = true;  // its size across depends on the size along
        if (pass_ == 1 && !items.empty()) {
          // Broken into lines at the size the last arrange gave it.
          for (std::size_t i = 0; i < items.size(); ++i) {
            if (const SizeRule rule = axisRule(items[i], along); rule.kind == SizeRule::Kind::Percent) {
              const glm::vec2 lo = sizesOf(items[i]).minimum;
              const glm::vec2 hi = sizesOf(items[i]).maximum;
              extents[i][along] = std::clamp(rule.value * 0.01F * node.trialMain, lo[along], hi[along]);
            }
          }
          size = glm::vec2{0.0F};
          const std::vector<Line> lines = breakLines(extents, along, node.trialMain, container->gap, true);
          for (const Line& line : lines) {
            float extent = container->gap * static_cast<float>(line.end - line.begin - 1);
            float cross = 0.0F;
            for (std::size_t i = line.begin; i < line.end; ++i) {
              extent += extents[i][along];
              cross = std::max(cross, extents[i][across]);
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
          node.wraps = true;
          // It can get as narrow as its widest word; with a width from the last arrange
          // pass, its height is that of the wrapped lines.
          smallest.x = widestWord(*font, *text);
          if (pass_ == 1) {
            const float width = std::max(node.trialWidth, smallest.x);
            const auto lines = wrapLines(*font, text->text, text->size, width, text->features);
            natural = {std::min(width, metrics.width), static_cast<float>(lines.size()) * metrics.lineHeight};
          }
          smallest.y = natural.y;
        }
        size = glm::max(size, natural);
        minimum = glm::max(minimum, smallest);
      } else {
        node.transient = true;  // measured again until its font is there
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
      } else {
        node.transient = true;
      }
    }
    sizes.autoMinimum = glm::min(minimum, size);
    return size;
  }

  LayoutStore& store_;
  const IRenderer& renderer_;
  float scale_;
  std::size_t pass_{0};  // 1: measured again with the widths the trial arrange gave
  bool trial_{false};
  std::vector<LayoutNode*> trialPath_;  // from the root to the entity being arranged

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
  // From scratch, whatever is kept (which this may overwrite, so it is dropped).
  detail::dropKeptLayout(root);
  LayoutStore store;
  detail::layOut(root, available, renderer, store);
}

void detail::layOut(flecs::entity root, glm::vec2 available, const IRenderer& renderer, LayoutStore& store) {
  PLUM_ZONE_SCOPED;
  PLUM_ZONE_VALUE(root.id());
  if (const char* name = root.name().c_str(); name != nullptr && *name != '\0') {
    PLUM_ZONE_TEXT(name, std::strlen(name));
  }
  const LayoutStore::Running running(store);
  Layouter layouter(renderer, store);
  const auto rootSize = [&] {
    const LayoutItem* item = root.try_get<LayoutItem>();
    if (item == nullptr) {
      return available;
    }
    glm::vec2 size = layouter.measure(root);
    for (int axis = 0; axis < 2; ++axis) {
      const SizeRule rule = axis == 0 ? item->width : item->height;
      if (rule.kind == SizeRule::Kind::Grow) {
        size[axis] = available[axis];
      } else if (rule.kind == SizeRule::Kind::Percent) {
        size[axis] = rule.value * 0.01F * available[axis];
      }
    }
    return size;
  };
  {
    PLUM_ZONE_SCOPED_N("Measure");
    layouter.measure(root);
  }
  // Wrapping text and containers: their height follows the width they get, so find the
  // widths first and measure once more with them.
  if (store.node(root.id()).wraps) {
    PLUM_ZONE_SCOPED_N("Second measure (wrapping)");
    layouter.measureWithArrangedWidths(root, rootSize());
  }
  {
    PLUM_ZONE_SCOPED_N("Arrange");
    layouter.arrange(root, rootSize());
  }
}

}  // namespace plum
