// SPDX-License-Identifier: MPL-2.0
#include "plum/ecs/layout.hpp"

#include <algorithm>
#include <cstring>
#include <cmath>
#include <limits>
#include <span>
#include <vector>

#include "text_spans.hpp"
#include "plum/core/profiling.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/text/text_layout.hpp"
#include "plum/text/utf8.hpp"
#include "layout_store.hpp"
#include "layout_transition.hpp"
#include "text_field_parts.hpp"

namespace plum {
namespace detail {
void registerLayoutCache(const flecs::world& world);  // layout_cache.cpp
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
// one item).
std::vector<Line> breakLines(const std::vector<glm::vec2>& sizes, int along, float space, float gap) {
  std::vector<Line> lines;
  std::size_t begin = 0;
  float used = 0.0F;
  for (std::size_t i = 0; i < sizes.size(); ++i) {
    const float extent = sizes[i][along];
    if (i > begin && used + gap + extent > space + 0.01F) {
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
    node.pins = false;
    if (const detail::PartLayout* part = entity.try_get<detail::PartLayout>()) {
      content.x = part->preferredWidth >= 0.0F ? part->preferredWidth : content.x;
      sizes.autoMinimum.x = part->minimumWidth >= 0.0F ? part->minimumWidth : sizes.autoMinimum.x;
      node.pins = part->pinned > 0;
    }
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
    }
    minimum = glm::min(minimum, maximum);
    content = glm::clamp(content, minimum, maximum);
    sizes.preferred = content;
    sizes.minimum = minimum;
    sizes.minimumAlong = layoutItemOf(entity).shrink <= 0.0F ? content : minimum;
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

  // Whether its height depends on the width it gets, by a text of its own.
  static bool textWraps(flecs::entity entity) {
    const TextVisual* text = entity.try_get<TextVisual>();
    const TextField* field = entity.try_get<TextField>();
    return (text != nullptr && text->wrap) || (field != nullptr && field->readOnly && field->multiline && !field->password);
  }

  void arrangeNow(flecs::entity entity, LayoutNode& node, glm::vec2 size) {
    if (!trial_) {
      entity.set<LayoutRect>({size, sizesOf(node).autoMinimum});
    } else if (textWraps(entity)) {
      assignTrial(node.trialWidth, size.x);
    }
    const LayoutContainer* stored = entity.try_get<LayoutContainer>();
    if (stored == nullptr) {
      return;
    }
    // A copy, like the items' rules below: components can move while items are arranged.
    const LayoutContainer container = *stored;
    const glm::vec2 scrollShift = trial_ ? glm::vec2{0.0F} : updateScroll(entity, node, size);
    const std::vector<flecs::entity> items = layoutChildren(entity);
    if (items.empty()) {
      return;
    }
    const glm::vec2 inner = glm::max(size - paddingSize(container), glm::vec2{0.0F});
    if (!container.columns.empty()) {
      arrangeGrid(sizesOf(node), container, items, inner, scrollShift);
    } else {
      arrangeLines(node, container, items, inner, node.pins ? withPins(entity, scrollShift) : ItemShift{.all = scrollShift});
    }
  }

  // What the items of a row or column are shifted by: scrolled content, but for the pinned first
  // ones (PartLayout).
  struct ItemShift {
    glm::vec2 all{0.0F};
    glm::vec2 pinned{0.0F};
    std::size_t pins{0};
    [[nodiscard]] glm::vec2 of(std::size_t item) const { return item < pins ? pinned : all; }
  };
  [[nodiscard]] ItemShift withPins(flecs::entity entity, glm::vec2 scrollShift) const {
    const detail::PartLayout& part = entity.get<detail::PartLayout>();
    return {.all = scrollShift, .pinned = scrollShift - snap({part.scrolled, 0.0F}), .pins = static_cast<std::size_t>(part.pinned)};
  }

  // Scroll containers: remembers content and viewport and keeps the offset in range. Returns
  // what the children are shifted by (whole pixels; others: nothing).
  glm::vec2 updateScroll(flecs::entity entity, const LayoutNode& node, glm::vec2 size) const {
    const ScrollContainer* scroll = entity.try_get<ScrollContainer>();
    ScrollState* state = entity.try_get_mut<ScrollState>();
    if (scroll == nullptr || state == nullptr) {
      return glm::vec2{0.0F};
    }
    state->content = glm::max(sizesOf(node).content, size);
    state->viewport = size;
    state->offset = glm::clamp(state->offset, glm::vec2{0.0F}, state->maxOffset());
    if (!scroll->horizontal) {
      state->offset.x = 0.0F;
    }
    if (!scroll->vertical) {
      state->offset.y = 0.0F;
    }
    state->target = glm::clamp(state->target, glm::vec2{0.0F}, state->maxOffset());
    const glm::vec2 shift = snap(state->offset);
    detail::placeScrollbarTracks(entity, *scroll, *state);
    return shift;
  }

  // The items of one line (a slice of the container's), with their rules and the sizes they
  // get.
  struct LineItems {
    std::size_t first;  // of the container's items
    std::span<const flecs::entity> items;
    std::span<const LayoutItem> rules;
    std::span<glm::vec2> sizes;
  };

  // A row or a column: one line of items, or several with wrapping.
  void arrangeLines(LayoutNode& node, const LayoutContainer& container, const std::vector<flecs::entity>& items,
                    glm::vec2 inner, const ItemShift& shift) {
    const int along = mainAxis(container);
    if (container.wrap && trial_) {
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
          const glm::vec2 minimum = axis == along ? sizesOf(item).minimumAlong : sizesOf(item).minimum;
          s[axis] = std::clamp(rule.value * 0.01F * inner[axis], minimum[axis], sizesOf(item).maximum[axis]);
        }
      }
      sizes.push_back(s);
    }

    // One line without wrapping (no allocation: this runs for every container).
    const Line single{0, items.size()};
    std::vector<Line> wrapped;
    if (container.wrap) {
      wrapped = breakLines(sizes, along, inner[along], container.gap);
    }
    const std::span<const Line> lines = container.wrap ? std::span<const Line>{wrapped} : std::span<const Line>{&single, 1};
    float linePosition = 0.0F;  // across, from the first line
    for (const Line& line : lines) {
      const std::size_t count = line.end - line.begin;
      const LineItems slice{.first = line.begin,
                            .items = std::span{items}.subspan(line.begin, count),
                            .rules = std::span{rules}.subspan(line.begin, count),
                            .sizes = std::span{sizes}.subspan(line.begin, count)};
      linePosition += arrangeLine(container, slice, inner, linePosition, shift) + container.gap;
    }
  }

  // Sizes and places the items of a line that starts at `linePosition` across; returns the
  // line's size across.
  float arrangeLine(const LayoutContainer& container, const LineItems& line, glm::vec2 inner, float linePosition,
                    const ItemShift& shift) {
    const int along = mainAxis(container);
    const int across = 1 - along;
    const std::size_t count = line.items.size();
    const float gaps = container.gap * static_cast<float>(count - 1);
    // Main axis: leftover space to the growing items by weight, or missing space taken
    // from the shrinkable ones (both within their min/max).
    resolveMainAxis(line, along, inner[along] - gaps);
    float used = gaps;
    for (const glm::vec2& size : line.sizes) {
      used += size[along];
    }
    // The line's size across: the whole inner size, or with wrapping its largest item.
    float lineCross = inner[across];
    if (container.wrap) {
      lineCross = 0.0F;
      for (std::size_t i = 0; i < count; ++i) {
        const float minimum = sizesOf(line.items[i]).minimum[across];
        lineCross = std::max(lineCross, std::min(line.sizes[i][across], std::max(inner[across], minimum)));
      }
    }
    const Spread spread = spreadLeftover(container, line.rules, inner[along] - used);
    float position = spread.start;
    for (std::size_t i = 0; i < count; ++i) {
      const flecs::entity item = line.items[i];
      const LayoutItem& rule = line.rules[i];
      glm::vec2& itemSize = line.sizes[i];
      const float offset = alignAcross(container, rule, sizesOf(item), across, lineCross, itemSize);
      if (rule.pushToEnd) {
        position += spread.push;
      }
      glm::vec2 topLeft{container.padding.x, container.padding.y};
      topLeft[along] += position;
      topLeft[across] += linePosition + offset;
      place(item, snap(topLeft) - shift.of(line.first + i));
      arrange(item, itemSize);
      position += itemSize[along] + spread.between;
    }
    return lineCross;
  }

  // Where a line's leftover space along the main axis goes.
  struct Spread {
    float start{0.0F};    // before the first item
    float between{0.0F};  // between items, the gap included
    float push{0.0F};     // before each item with pushToEnd
  };
  // Pushed items take it, else justify spends it.
  static Spread spreadLeftover(const LayoutContainer& container, std::span<const LayoutItem> rules, float leftover) {
    Spread spread{.between = container.gap};
    if (leftover <= 0.01F) {
      return spread;
    }
    const auto pushed = std::ranges::count_if(rules, &LayoutItem::pushToEnd);
    if (pushed > 0) {
      spread.push = leftover / static_cast<float>(pushed);
      return spread;
    }
    switch (container.justify) {
      case LayoutJustify::Start:
        break;
      case LayoutJustify::Center:
        spread.start = leftover * 0.5F;
        break;
      case LayoutJustify::End:
        spread.start = leftover;
        break;
      case LayoutJustify::SpaceBetween:
        if (rules.size() > 1) {
          spread.between += leftover / static_cast<float>(rules.size() - 1);
        }
        break;
    }
    return spread;
  }

  // Cross axis: Grow items and Stretch alignment fill the line; others keep their size. A
  // fixed or percentage size across is kept even under Stretch (like CSS's definite sizes).
  // Sets the size across and returns the item's offset in the line.
  static float alignAcross(const LayoutContainer& container, const LayoutItem& rule, const MeasuredSizes& limits,
                           int across, float lineCross, glm::vec2& itemSize) {
    const SizeRule acrossRule = across == 0 ? rule.width : rule.height;
    const bool definite = acrossRule.kind == SizeRule::Kind::Fixed || acrossRule.kind == SizeRule::Kind::Percent;
    const LayoutAlign align = rule.alignSelf.value_or(container.align);
    const bool fills = (align == LayoutAlign::Stretch && !definite) || acrossRule.kind == SizeRule::Kind::Grow;
    if (fills) {
      itemSize[across] = std::clamp(lineCross, limits.minimum[across], limits.maximum[across]);
    } else if (itemSize[across] > lineCross) {
      itemSize[across] = std::max(lineCross, limits.minimum[across]);  // narrowed to fit
    }
    const float room = lineCross - itemSize[across];
    return align == LayoutAlign::Center ? room * 0.5F : align == LayoutAlign::End ? room : 0.0F;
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
      const glm::vec2 childMin = sizesOf(items[i]).minimumAlong;  // a cell keeps both ways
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
      const glm::vec2 minimum = sizesOf(item).minimumAlong;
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
          itemSize.y = std::clamp(heights[r], sizesOf(item).minimumAlong.y, sizesOf(item).maximum.y);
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
  void resolveMainAxis(const LineItems& line, int along, float space) {
    const std::size_t n = line.items.size();
    float basis = 0.0F;
    for (std::size_t i = 0; i < n; ++i) {
      basis += line.sizes[i][along];
    }
    const bool growing = space > basis;
    std::vector<float> factor(n, 0.0F);
    for (std::size_t i = 0; i < n; ++i) {
      const LayoutItem& item = line.rules[i];
      const SizeRule rule = along == 0 ? item.width : item.height;
      if (growing) {
        factor[i] = rule.kind == SizeRule::Kind::Grow ? rule.value : 0.0F;
      } else {
        factor[i] = std::max(item.shrink, 0.0F) * line.sizes[i][along];
      }
    }
    std::vector<bool> frozen(n, false);
    std::vector<float> target(n);
    for (std::size_t i = 0; i < n; ++i) {
      target[i] = line.sizes[i][along];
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
          flexBasis += line.sizes[i][along];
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
        const float wanted = line.sizes[i][along] + (free * factor[i] / total);
        const float lo = sizesOf(line.items[i]).minimum[along];
        const float hi = sizesOf(line.items[i]).maximum[along];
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
      line.sizes[i][along] = target[i];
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

  // What content needs: its size, and the least it gets by with.
  struct Needs {
    glm::vec2 size{0.0F};
    glm::vec2 minimum{0.0F};
    void include(const Needs& other) {
      size = glm::max(size, other.size);
      minimum = glm::max(minimum, other.minimum);
    }
  };

  // What the entity's own content needs: its layout children (for containers), or its
  // text, image or path. Boxes have no content size of their own.
  // Records the automatic minimum (see LayoutItem::minSize) in `sizes`.
  glm::vec2 contentSize(flecs::entity entity, LayoutNode& node, MeasuredSizes& sizes) {
    Needs needs;
    if (const LayoutContainer* container = entity.try_get<LayoutContainer>()) {
      needs = containerNeeds(entity, *container, node, sizes);
    }
    if (const TextVisual* text = entity.try_get<TextVisual>()) {
      needs.include(textNeeds(*text, node));
    }
    if (const ImageVisual* image = entity.try_get<ImageVisual>()) {
      needs.include({.size = image->size, .minimum = image->size});
    }
    if (const PathVisual* path = entity.try_get<PathVisual>()) {
      const glm::vec2 size = detail::pathSize(*path, entity.try_get<LayoutItem>());
      needs.include({.size = size, .minimum = size});
    }
    if (const TextField* field = entity.try_get<TextField>()) {
      needs.include(fieldNeeds(*field, detail::fieldTextSize(entity.world(), *field), node));
    }
    sizes.autoMinimum = glm::min(needs.minimum, needs.size);
    return needs.size;
  }

  Needs containerNeeds(flecs::entity entity, const LayoutContainer& container, LayoutNode& node, MeasuredSizes& sizes) {
    Needs needs;
    const std::vector<flecs::entity> items = layoutChildren(entity);
    if (!container.columns.empty()) {
      measureGrid(node, sizes, container, items, needs.size, needs.minimum);
    } else {
      needs = lineNeeds(container, node, items);
    }
    needs.size += paddingSize(container);
    needs.minimum += paddingSize(container);
    if (const ScrollContainer* scroll = entity.try_get<ScrollContainer>()) {
      // Along a scrolling axis the content scrolls instead of needing room.
      if (scroll->horizontal) {
        needs.minimum.x = paddingSize(container).x;
      }
      if (scroll->vertical) {
        needs.minimum.y = paddingSize(container).y;
      }
    }
    return needs;
  }

  // A row or a column.
  Needs lineNeeds(const LayoutContainer& container, LayoutNode& node, const std::vector<flecs::entity>& items) {
    const int along = mainAxis(container);
    const int across = 1 - along;
    Needs needs;
    std::vector<glm::vec2> extents;
    for (const flecs::entity item : items) {
      const glm::vec2 child = measureItem(node, item);
      extents.push_back(child);
      needs.size[along] += child[along];
      needs.size[across] = std::max(needs.size[across], child[across]);
      const float childAlong = sizesOf(item).minimumAlong[along];
      if (container.wrap) {
        // Each item can take a line of its own.
        needs.minimum[along] = std::max(needs.minimum[along], childAlong);
      } else {
        needs.minimum[along] += childAlong;
      }
      needs.minimum[across] = std::max(needs.minimum[across], sizesOf(item).minimum[across]);
    }
    if (!items.empty()) {
      const float gaps = container.gap * static_cast<float>(items.size() - 1);
      needs.size[along] += gaps;
      if (!container.wrap) {
        needs.minimum[along] += gaps;
      }
    }
    if (container.wrap) {
      node.wraps = true;  // its size across depends on the size along
      if (pass_ == 1 && !items.empty()) {
        needs.size = wrappedSize(container, node, items, extents);
        needs.minimum[across] = std::max(needs.minimum[across], needs.size[across]);
      }
    }
    return needs;
  }

  // The size of wrapping items (`extents`), broken into lines at the size the last arrange
  // gave the container.
  glm::vec2 wrappedSize(const LayoutContainer& container, const LayoutNode& node, const std::vector<flecs::entity>& items,
                        std::vector<glm::vec2>& extents) {
    const int along = mainAxis(container);
    const int across = 1 - along;
    for (std::size_t i = 0; i < items.size(); ++i) {
      if (const SizeRule rule = axisRule(items[i], along); rule.kind == SizeRule::Kind::Percent) {
        const glm::vec2 lo = sizesOf(items[i]).minimumAlong;
        const glm::vec2 hi = sizesOf(items[i]).maximum;
        extents[i][along] = std::clamp(rule.value * 0.01F * node.trialMain, lo[along], hi[along]);
      }
    }
    glm::vec2 size{0.0F};
    const std::vector<Line> lines = breakLines(extents, along, node.trialMain, container.gap);
    for (const Line& line : lines) {
      float extent = container.gap * static_cast<float>(line.end - line.begin - 1);
      float cross = 0.0F;
      for (std::size_t i = line.begin; i < line.end; ++i) {
        extent += extents[i][along];
        cross = std::max(cross, extents[i][across]);
      }
      size[along] = std::max(size[along], extent);
      size[across] += cross;
    }
    size[across] += container.gap * static_cast<float>(lines.size() - 1);
    return size;
  }

  Needs textNeeds(const TextVisual& text, LayoutNode& node) const {
    const auto font = renderer_.font(text.font.id());
    if (!font) {
      node.transient = true;  // measured again until its font is there
      return {};
    }
    // Shaped like drawing; builds the glyphs it needs (measures real glyphs, not .notdef).
    const std::vector<FontRange> fonts = detail::spanFonts(text, renderer_, &node.transient);
    const TextMetrics metrics = measureText(*font, text.text, text.size, text.features, fonts, text.direction);
    const glm::vec2 natural{metrics.width, metrics.height};
    if (!text.wrap) {
      return {.size = natural, .minimum = natural};
    }
    node.wraps = true;
    // It can get as narrow as its widest word; with a width from the last arrange pass, its
    // height is that of the wrapped lines.
    Needs needs{.size = natural, .minimum = {narrowestWrap(*font, text.text, text.size, text.features, fonts, text.direction), natural.y}};
    if (pass_ == 1) {
      const float width = std::max(node.trialWidth, needs.minimum.x);
      const auto lines = wrapLines(*font, text.text, text.size, width, text.features, fonts, text.direction);
      needs.size = {std::min(width, metrics.width), static_cast<float>(lines.size()) * metrics.lineHeight};
      needs.minimum.y = needs.size.y;
    }
    return needs;
  }

  // Nobody types into it, so it fits its text; as high as the wrapped lines once an arrange
  // pass gave it a width.
  Needs readOnlyNeeds(const TextField& field, float size, SlugFont& font, LayoutNode& node) const {
    const std::string& shown = field.text.empty() ? field.placeholder : field.text;
    const float width = measureText(font, shown, size, field.features, {}, field.direction).width + 1.0F;  // the caret at the end
    const auto rows = static_cast<std::size_t>(field.multiline ? std::max(field.rows, 1) : 1);
    std::size_t lines = rows;
    if (field.multiline) {
      node.wraps = true;
      const float inner = pass_ == 1 ? std::max(node.trialWidth - (2.0F * field.padding.x), 1.0F) : 0.0F;  // 0: no wrapping
      lines = std::max(rows, wrapLines(font, shown, size, inner, field.features, {}, field.direction).size());
    }
    // With less room it scrolls.
    const float lineHeight = detail::textFieldLineHeight(field, size, font.data());
    return {.size = glm::vec2{width, static_cast<float>(lines) * lineHeight} + (2.0F * field.padding),
            .minimum = glm::vec2{size, static_cast<float>(rows) * lineHeight} + (2.0F * field.padding)};
  }

  // Sized by the placeholder, never by the typed text: a field that follows its text pushes
  // its neighbours around while typing, and since layout runs before input each frame, its
  // scroll would lag one frame behind its width (visible jitter).
  Needs fieldNeeds(const TextField& field, float size, LayoutNode& node) const {
    const auto font = renderer_.font(field.font.id());
    if (!font) {
      node.transient = true;
      return {};
    }
    if (field.readOnly && !field.password) {
      return readOnlyNeeds(field, size, *font, node);
    }
    float placeholder = measureText(*font, field.placeholder, size, field.features, {}, field.direction).width;
    if (field.multiline) {
      placeholder = std::min(placeholder, 12.0F * size);  // it wraps
    }
    const float rows = field.multiline ? static_cast<float>(std::max(field.rows, 1)) : 1.0F;
    const float height = rows * detail::textFieldLineHeight(field, size, font->data());
    // Text fields scroll their text, so they can get as narrow as one em.
    return {.size = glm::vec2{placeholder + 1.0F, height} + (2.0F * field.padding),
            .minimum = glm::vec2{size, height} + (2.0F * field.padding)};
  }

  LayoutStore& store_;
  const IRenderer& renderer_;
  float scale_;
  std::size_t pass_{0};  // 1: measured again with the widths the trial arrange gave
  bool trial_{false};
  std::vector<LayoutNode*> trialPath_;  // from the root to the entity being arranged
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

void registerLayoutComponents(const flecs::world& world) {
  world.component<Floating>();
  // A child that becomes Floating after it was laid out must not keep its old rect (it
  // would stay its hit area and its drawn size).
  world.observer("FloatingDropsLayoutRect").with<Floating>().event(flecs::OnAdd).each([](flecs::entity e) {
    e.remove<LayoutRect>();
  });
  world.component<LayoutItem>().add(flecs::With, world.component<Transform2D>());
  world.component<LayoutContainer>().add(flecs::With, world.component<Transform2D>());
  world.component<LayoutRect>();
  world.component<detail::PartLayout>();
  world.component<detail::ClipsOverflow>();
  detail::registerLayoutCache(world);
  detail::registerLayoutTransitions(world);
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
