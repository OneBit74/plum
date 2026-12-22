// Tree view: rows for the visible items, kept per key; expand/collapse, selection, keyboard.
#include "widget_parts.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

#include "plum/core/profiling.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/text/utf8.hpp"

namespace plum {

using namespace detail;  // the shared helpers and per-type steps (widget_parts.hpp)

namespace {

constexpr std::string_view kCollapsedArrow = "\xE2\x80\xBA";  // U+203A, as a submenu's arrow
constexpr std::string_view kExpandedArrow = "\xE2\x8C\x84";   // U+2304, as a dropdown's arrow
constexpr float kDoubleClickSeconds = 0.4F;
constexpr float kSearchPause = 1.0F;  // seconds after which typing starts a new search
constexpr float kRowPadding = 2.0F;
constexpr float kRowLeft = 4.0F;
constexpr float kDragStart = 4.0F;   // pixels the pointer moves before a press drags its row
constexpr float kDropLine = 2.0F;    // thickness of the line between rows that a drop goes to

// A row's parts and what they show now (so updates touch only what changed).
struct TreeRowParts {
  flecs::entity arrow;
  flecs::entity label;
  flecs::entity icon{};  // made when needed
  int shownIcon{-1};
  int depth{-1};
  bool selected{false};
};

// Stands for rows a virtualized tree does not make (outside the scroll container's view):
// as high as those rows with the gaps between them.
struct TreeSpacer {};

// Rows made around the view of a virtualized tree, above and below it.
constexpr std::ptrdiff_t kOverscanRows = 8;
// Rows made before their height is known (the first update of a virtualized tree).
constexpr std::size_t kFirstRows = 32;

// Which visible items (by position in the visible list: slots) get rows, end exclusive.
struct SlotRange {
  std::ptrdiff_t first{0};
  std::ptrdiff_t end{-1};  // -1: all
  friend bool operator==(const SlotRange&, const SlotRange&) = default;
};

// What the rows were last built from: unchanged trees skip the rebuild.
struct TreeViewSeen {
  std::vector<TreeItem> items;
  std::vector<std::uint64_t> expanded;
  std::optional<std::uint64_t> selected;
  std::vector<TreeIcon> icons;
  glm::vec4 iconColor{0.0F};      // the theme's, for icons without their own
  glm::vec4 selectedColor{0.0F};  // ... for the selected row's icon
  float size{0.0F};
  float indent{0.0F};
  std::size_t rows{0};
  SlotRange slots{};
  float rowHeight{0.0F};  // measured from a laid-out row; 0: not yet
};

float treeTextSize(const flecs::entity tree, float size) {
  return size > 0.0F ? size : themeOf(tree.world()).textSize;
}

bool hasChildrenAt(const std::vector<TreeItem>& items, std::size_t i) {
  return items[i].hasChildren || (i + 1 < items.size() && items[i + 1].depth > items[i].depth);
}

// Indices of the shown items: top-level ones and those whose ancestors are all expanded.
std::vector<std::size_t> visibleItems(const TreeView& tree) {
  const std::unordered_set<std::uint64_t> expanded(tree.expanded.begin(), tree.expanded.end());
  std::vector<std::size_t> shown;
  int hideBelow = -1;  // items deeper than this are inside a collapsed item
  for (std::size_t i = 0; i < tree.items.size(); ++i) {
    const TreeItem& item = tree.items[i];
    if (hideBelow >= 0 && item.depth > hideBelow) {
      continue;
    }
    hideBelow = -1;
    shown.push_back(i);
    if (hasChildrenAt(tree.items, i) && !expanded.contains(item.key)) {
      hideBelow = item.depth;
    }
  }
  return shown;
}

std::optional<std::size_t> indexOf(const TreeView& tree, std::uint64_t key) {
  for (std::size_t i = 0; i < tree.items.size(); ++i) {
    if (tree.items[i].key == key) {
      return i;
    }
  }
  return std::nullopt;
}

// The item `i` is nested in.
std::optional<std::size_t> parentOf(const std::vector<TreeItem>& items, std::size_t i) {
  for (std::size_t j = i; j-- > 0;) {
    if (items[j].depth < items[i].depth) {
      return j;
    }
  }
  return std::nullopt;
}

bool isInside(const std::vector<TreeItem>& items, std::size_t item, std::size_t ancestor) {
  for (std::optional<std::size_t> p = parentOf(items, item); p; p = parentOf(items, *p)) {
    if (*p == ancestor) {
      return true;
    }
  }
  return false;
}

flecs::entity rowOf(flecs::entity tree, std::uint64_t key) {
  flecs::entity found;
  if (!tree.is_valid()) {
    return found;
  }
  tree.children([&](flecs::entity child) {
    if (const TreeRow* row = child.try_get<TreeRow>(); row != nullptr && row->key == key && !found.is_valid()) {
      found = child;
    }
  });
  return found;
}

void select(flecs::entity tree, std::uint64_t key, bool focus) {
  TreeView& t = tree.ensure<TreeView>();
  const bool changed = t.selected != key;
  t.selected = key;
  if (focus) {
    t.pendingFocus = key;  // updateTreeView() asks for it once the row exists
  }
  tree.modified<TreeView>();
  if (changed) {
    tree.emit<TreeSelectionChanged>({key});
  }
}

// Expands or collapses `key` for the user: emits TreeExpanded; collapsing the item around
// the selected one selects it (the selected row would disappear).
void setExpandedByUser(flecs::entity tree, std::uint64_t key, bool expanded) {
  TreeView& t = tree.ensure<TreeView>();
  if (treeExpanded(t, key) == expanded) {
    return;
  }
  if (expanded) {
    t.expanded.push_back(key);
  } else {
    std::erase(t.expanded, key);
  }
  bool selectCollapsed = false;
  bool focusInside = false;
  if (!expanded && t.selected) {
    const std::optional<std::size_t> item = indexOf(t, key);
    const std::optional<std::size_t> selected = indexOf(t, *t.selected);
    selectCollapsed = item && selected && isInside(t.items, *selected, *item);
    tree.children([&](flecs::entity row) { focusInside = focusInside || (row.has<TreeRow>() && row.has<Focused>()); });
  }
  tree.modified<TreeView>();
  tree.emit<TreeExpanded>({key, expanded});
  if (selectCollapsed) {
    select(tree, key, focusInside);
  }
}

// Whether a click at `pointer` (window pixels) is on the arrow: in the arrow's own
// coordinates, against its laid-out rect.
bool onArrow(flecs::entity arrow, glm::vec2 pointer) {
  const WorldTransform2D* world = arrow.try_get<WorldTransform2D>();
  const LayoutRect* rect = arrow.try_get<LayoutRect>();
  if (world == nullptr || rect == nullptr || std::abs(glm::determinant(world->matrix)) < 1e-12F) {
    return false;
  }
  const glm::vec2 local{glm::inverse(world->matrix) * glm::vec3{pointer, 1.0F}};
  return local.x >= 0.0F && local.y >= 0.0F && local.x <= rect->size.x && local.y <= rect->size.y;
}

void onRowClick(flecs::entity row, Click& click) {
  click.handled = true;
  const flecs::entity tree = row.parent();
  if (!tree.is_valid() || !tree.has<TreeView>()) {
    return;
  }
  const std::uint64_t key = row.get<TreeRow>().key;
  const TreeView& t = tree.get<TreeView>();
  const std::optional<std::size_t> index = indexOf(t, key);
  if (!index) {
    return;
  }
  const bool parent = hasChildrenAt(t.items, *index);
  // A pointer click on the arrow (keyboard and screen-reader clicks have no position over
  // the row: only a hovered row is clicked by the pointer).
  if (parent && row.has<Hovered>() && onArrow(row.get<TreeRowParts>().arrow, click.position)) {
    tree.ensure<TreeView>().lastClickTime = -1.0F;  // two quick arrow clicks are no double click
    setExpandedByUser(tree, key, !treeExpanded(t, key));
    return;
  }
  const float now = widgetSeconds(tree.world());
  const bool twice = t.lastClickKey == key && t.lastClickTime >= 0.0F && now - t.lastClickTime < kDoubleClickSeconds;
  TreeView& state = tree.ensure<TreeView>();
  state.lastClickKey = key;
  state.lastClickTime = twice ? -1.0F : now;
  select(tree, key, true);
  if (twice) {
    if (parent) {
      setExpandedByUser(tree, key, !treeExpanded(tree.get<TreeView>(), key));
    }
    tree.emit<TreeActivated>({key});
  }
}

// The item the keyboard acts on: the one focus is moving to, else the focused row's, else
// the selected one.
std::optional<std::uint64_t> currentKey(flecs::entity tree) {
  std::optional<std::uint64_t> key = tree.get<TreeView>().pendingFocus;
  if (key) {
    return key;
  }
  tree.children([&](flecs::entity row) {
    if (const TreeRow* r = row.try_get<TreeRow>(); r != nullptr && row.has<Focused>()) {
      key = r->key;
    }
  });
  return key ? key : tree.get<TreeView>().selected;
}

void onTreeKey(flecs::entity tree, KeyInput& input) {
  if (input.event.action == KeyAction::Release || input.event.modifiers != KeyModifiers{}) {
    return;
  }
  const TreeView& t = tree.get<TreeView>();
  const std::vector<std::size_t> shown = visibleItems(t);
  if (shown.empty()) {
    return;
  }
  const std::optional<std::uint64_t> current = currentKey(tree);
  const std::optional<std::size_t> index = current ? indexOf(t, *current) : std::nullopt;
  const auto at = index ? std::ranges::find(shown, *index) : shown.end();
  const std::ptrdiff_t pos = at == shown.end() ? -1 : at - shown.begin();
  const auto count = static_cast<std::ptrdiff_t>(shown.size());
  const auto keyAt = [&](std::ptrdiff_t p) { return t.items[shown[static_cast<std::size_t>(p)]].key; };
  switch (input.event.key) {
    case Key::Down: select(tree, keyAt(pos < 0 ? 0 : std::min(pos + 1, count - 1)), true); break;
    case Key::Up: select(tree, keyAt(pos < 0 ? 0 : std::max(pos - 1, std::ptrdiff_t{0})), true); break;
    case Key::Home: select(tree, keyAt(0), true); break;
    case Key::End: select(tree, keyAt(count - 1), true); break;
    case Key::Right:
      if (pos >= 0 && hasChildrenAt(t.items, *index)) {
        if (!treeExpanded(t, *current)) {
          setExpandedByUser(tree, *current, true);
        } else if (pos + 1 < count && t.items[shown[static_cast<std::size_t>(pos + 1)]].depth > t.items[*index].depth) {
          select(tree, keyAt(pos + 1), true);  // the first child
        }
      }
      break;
    case Key::Left:
      if (pos >= 0) {
        if (hasChildrenAt(t.items, *index) && treeExpanded(t, *current)) {
          setExpandedByUser(tree, *current, false);
        } else if (const std::optional<std::size_t> parent = parentOf(t.items, *index)) {
          select(tree, t.items[*parent].key, true);
        }
      }
      break;
    case Key::Enter:
      if (pos >= 0) {
        tree.emit<TreeActivated>({*current});
      }
      break;
    case Key::Space:
      if (pos >= 0) {
        select(tree, *current, true);
      }
      break;
    default: return;
  }
  input.handled = true;
}

std::string lowerAscii(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return text;
}

// Type-to-search: letters typed within a second of each other form a prefix; a new search
// starts after the current row, a longer prefix may stay on it.
void onTreeText(flecs::entity tree, TextInput& input) {
  if (input.codepoint == U' ') {
    return;  // Space selects (KeyInput)
  }
  TreeView& t = tree.ensure<TreeView>();
  const float now = widgetSeconds(tree.world());
  if (now - t.lastTyped > kSearchPause || t.lastTyped < 0.0F) {
    t.search.clear();
  }
  t.lastTyped = now;
  std::string letter;
  appendUtf8(letter, input.codepoint);
  t.search += lowerAscii(letter);
  input.handled = true;
  const std::vector<std::size_t> shown = visibleItems(t);
  if (shown.empty()) {
    return;
  }
  const std::optional<std::uint64_t> current = currentKey(tree);
  const std::optional<std::size_t> index = current ? indexOf(t, *current) : std::nullopt;
  const auto at = index ? std::ranges::find(shown, *index) : shown.end();
  const std::size_t pos = at == shown.end() ? 0 : static_cast<std::size_t>(at - shown.begin());
  const std::size_t first = at == shown.end() ? 0 : (t.search.size() > letter.size() ? pos : pos + 1);
  for (std::size_t n = 0; n < shown.size(); ++n) {
    const TreeItem& item = t.items[shown[(first + n) % shown.size()]];
    if (lowerAscii(item.label).starts_with(t.search)) {
      select(tree, item.key, true);
      return;
    }
  }
}

// The part of the tree the nearest vertical scroll container around it shows, as a span of
// y in the tree's own coordinates; nullopt outside one (or before it is laid out). Layout
// writes children's positions shifted by the scroll offset, so the sum of positions up to
// the container is where the tree is in the container's view.
std::optional<glm::vec2> viewedSpan(flecs::entity tree) {
  float y = 0.0F;
  for (flecs::entity e = tree; e.is_valid() && e.id() != 0; e = e.parent()) {
    if (e != tree) {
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

// The slots that get rows: those in view with kOverscanRows on each side (not clamped to
// the number of visible items); all outside a scroll container; the first kFirstRows while
// the row height is unknown.
SlotRange slotsInView(flecs::entity tree, float rowHeight) {
  const std::optional<glm::vec2> span = viewedSpan(tree);
  if (!span) {
    return {};
  }
  if (rowHeight <= 0.0F) {
    return {.first = 0, .end = static_cast<std::ptrdiff_t>(kFirstRows)};
  }
  const LayoutContainer* layout = tree.try_get<LayoutContainer>();
  const float top = layout != nullptr ? layout->padding.y : 0.0F;
  const float pitch = rowHeight + (layout != nullptr ? layout->gap : 0.0F);
  const auto first = static_cast<std::ptrdiff_t>(std::floor((span->x - top) / pitch)) - kOverscanRows;
  const auto end = static_cast<std::ptrdiff_t>(std::ceil((span->y - top) / pitch)) + kOverscanRows;
  return {.first = std::max(first, std::ptrdiff_t{0}), .end = std::max(end, std::ptrdiff_t{0})};
}

// The height of a laid-out row (all rows are one line of the same size), or 0.
float measuredRowHeight(std::span<const flecs::entity> rows) {
  for (const flecs::entity row : rows) {
    if (const LayoutRect* rect = row.try_get<LayoutRect>(); rect != nullptr && rect->size.y > 0.0F) {
      return rect->size.y;
    }
  }
  return 0.0F;
}

flecs::entity makeSpacer(flecs::entity tree) {
  return tree.world()
      .entity()
      .child_of(tree)
      .add<WidgetPart>()
      .add<TreeSpacer>()
      .set<Transform2D>({})
      .set<LayoutItem>({SizeRule::fixed(0.0F), SizeRule::fixed(0.0F)});
}

// The row under `pointer` (window pixels) and where in it, in each row's own coordinates;
// nullopt over no row.
std::optional<std::pair<flecs::entity, TreeDropPlace>> dropAt(flecs::entity tree, glm::vec2 pointer) {
  std::optional<std::pair<flecs::entity, TreeDropPlace>> found;
  tree.children([&](flecs::entity row) {
    const WorldTransform2D* world = row.try_get<WorldTransform2D>();
    const LayoutRect* rect = row.try_get<LayoutRect>();
    if (found || !row.has<TreeRow>() || world == nullptr || rect == nullptr ||
        std::abs(glm::determinant(world->matrix)) < 1e-12F) {
      return;
    }
    const glm::vec2 local{glm::inverse(world->matrix) * glm::vec3{pointer, 1.0F}};
    if (local.x < 0.0F || local.y < 0.0F || local.x > rect->size.x || local.y > rect->size.y) {
      return;
    }
    const float quarter = rect->size.y * 0.25F;
    found.emplace(row, local.y < quarter                  ? TreeDropPlace::Before
                       : local.y > rect->size.y - quarter ? TreeDropPlace::After
                                                          : TreeDropPlace::Inside);
  });
  return found;
}

// Shows where the dragged item would go: a line above or below the target row (from its
// indent), or the row tinted; hidden over no row. The marker is a part of the tree placed
// in its coordinates (rows are its children), so it turns with it.
void showDropMarker(flecs::entity tree, const TreeDrag& drag, flecs::entity row) {
  if (!drag.marker.is_alive()) {
    return;
  }
  if (!row.is_valid()) {
    drag.marker.add<Hidden>();
    return;
  }
  const flecs::world world = tree.world();
  const Theme& theme = themeOf(world);
  const glm::vec2 at = row.get<Transform2D>().position;
  const glm::vec2 size = row.get<LayoutRect>().size;
  const float indent = row.has<LayoutContainer>() ? row.get<LayoutContainer>().padding.x : 0.0F;
  BoxVisual box{.pivot = {0.0F, 0.0F}};
  glm::vec2 position = at;
  if (drag.place == TreeDropPlace::Inside) {
    box.size = size;
    box.color = glm::vec4{glm::vec3{theme[ThemeColor::Accent]}, 0.3F};
    box.cornerRadii = CornerRadii{theme.radius(ThemeRadius::Control)};
  } else {
    position = at + glm::vec2{indent, (drag.place == TreeDropPlace::Before ? 0.0F : size.y) - (kDropLine * 0.5F)};
    box.size = {std::max(size.x - indent, 0.0F), kDropLine};
    box.color = theme[ThemeColor::Accent];
    box.cornerRadii = CornerRadii{kDropLine * 0.5F};
  }
  drag.marker.set<BoxVisual>(box);
  drag.marker.set<Transform2D>({.position = position});
  drag.marker.remove<Hidden>();
}

// A press held on a row of a draggable tree: past kDragStart pixels it drags the row's
// item, showing where it would go; the release over a row asks for the move.
void onRowHeld(flecs::entity row, const PointerHeld& held) {
  const flecs::entity tree = row.parent();
  if (!tree.is_valid() || !tree.has<TreeView>() || !tree.has<TreeDrag>() ||
      (!tree.get<TreeView>().draggable && !tree.get<TreeView>().dragOut)) {
    return;
  }
  TreeDrag drag = tree.get<TreeDrag>();
  if (!drag.held) {  // the press
    drag = {.held = true, .key = row.get<TreeRow>().key, .start = held.position, .marker = drag.marker};
  }
  if (!drag.dragging && glm::distance(held.position, drag.start) >= kDragStart) {
    drag.dragging = true;
  }
  if (drag.dragging) {
    const TreeView& t = tree.get<TreeView>();
    drag.target.reset();
    flecs::entity over;
    if (const auto at = t.draggable ? dropAt(tree, held.position) : std::nullopt) {
      const std::uint64_t target = at->first.get<TreeRow>().key;
      const std::optional<std::size_t> item = indexOf(t, drag.key);
      const std::optional<std::size_t> onto = indexOf(t, target);
      // Not onto itself nor into its own subtree.
      if (item && onto && *item != *onto && !isInside(t.items, *onto, *item)) {
        drag.target = target;
        drag.place = at->second;
        over = at->first;
      }
    }
    showDropMarker(tree, drag, over);
  }
  if (drag.dragging && tree.get<TreeView>().dragOut) {
    tree.emit<TreeItemDragged>({.key = drag.key, .position = held.position, .released = held.released});
  }
  if (!held.released) {
    tree.set<TreeDrag>(drag);
    return;
  }
  tree.set<TreeDrag>({.marker = drag.marker});
  if (drag.marker.is_alive()) {
    drag.marker.add<Hidden>();
  }
  if (drag.dragging) {
    tree.ensure<TreeView>().lastClickTime = -1.0F;  // a drag is no first click
    if (drag.target) {
      tree.emit<TreeItemDropped>({.key = drag.key, .target = *drag.target, .place = drag.place});
    }
  }
}

flecs::entity makeRow(flecs::entity tree, std::uint64_t key, float size) {
  flecs::world world = tree.world();
  const flecs::entity row = world.entity()
                                .child_of(tree)
                                .add<WidgetPart>()
                                .set<TreeRow>({key, 0})
                                .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                .set<LayoutContainer>({.direction = LayoutDirection::Row,
                                                       .padding = {kRowLeft, kRowPadding, 8, kRowPadding},
                                                       .gap = 4,
                                                       .align = LayoutAlign::Center})
                                .set<BoxVisual>({})
                                .add<Interactive>()
                                .add<TracksPointer>()  // presses held: dragging (TreeView::draggable, dragOut)
                                .add<Focusable>();
  const flecs::entity arrow = world.entity()
                                  .child_of(row)
                                  .add<WidgetPart>()
                                  .add<TreeArrow>()
                                  // As high as the row: the whole height takes the click.
                                  .set<LayoutItem>({.width = SizeRule::fixed(std::round(size)),
                                                    .height = SizeRule::fit(),
                                                    .alignSelf = LayoutAlign::Stretch})
                                  .set<TextVisual>({.size = size, .align = TextAlign::Center});
  const flecs::entity label = world.entity()
                                  .child_of(row)
                                  .add<WidgetPart>()
                                  .set<LayoutItem>({SizeRule::grow(), SizeRule::fit()})
                                  .set<TextVisual>({.size = size});
  row.set<TreeRowParts>({.arrow = arrow, .label = label});
  row.observe<Click>([](flecs::entity self, Click& click) { onRowClick(self, click); });
  row.observe<PointerHeld>([](flecs::entity self, PointerHeld& held) { onRowHeld(self, held); });
  return row;
}

constexpr float kIconUnits = 16.0F;  // TreeIcon's square

// An icon's drawing at `size` pixels.
PathVisual iconVisual(const TreeIcon& icon, float size, glm::vec4 color) {
  const float scale = size / kIconUnits;
  PathVisual visual;
  for (const Subpath& subpath : icon.path.subpaths()) {
    for (std::size_t i = 0; i < subpath.segments.size(); ++i) {
      const PathSegment& s = subpath.segments[i];
      if (i == 0) {
        visual.path.moveTo(s.p[0] * scale);
      }
      switch (s.kind) {
        case PathSegment::Kind::Line: visual.path.lineTo(s.p[1] * scale); break;
        case PathSegment::Kind::Quadratic: visual.path.quadTo(s.p[1] * scale, s.p[2] * scale); break;
        case PathSegment::Kind::Cubic: visual.path.cubicTo(s.p[1] * scale, s.p[2] * scale, s.p[3] * scale); break;
      }
    }
    if (subpath.closed) {
      visual.path.close();
    }
  }
  if (icon.stroke > 0.0F) {
    visual.stroke = Stroke{.width = icon.stroke * scale, .color = color, .cap = LineCap::Round, .join = LineJoin::Round};
  } else {
    visual.fill = color;
  }
  return visual;
}

// Shows icon `index` of the tree (-1: none) in a row, in `color` if given, else in its own
// or `themeColor`. `restyle`: the icons, their size or their color changed.
void showIcon(flecs::entity row, TreeRowParts& parts, const TreeView& tree, int index, float size,
              std::optional<glm::vec4> color, glm::vec4 themeColor, bool restyle) {
  if (index < 0 || static_cast<std::size_t>(index) >= tree.icons.size()) {
    index = -1;
  }
  if (index == parts.shownIcon && (index < 0 || !restyle)) {
    return;
  }
  parts.shownIcon = index;
  if (index < 0) {
    parts.icon.add<Hidden>();
    markLayoutDirty(row);
    return;
  }
  if (!parts.icon.is_valid()) {
    parts.icon = row.world().entity().child_of(row).add<WidgetPart>().add<TreeIconPart>().set<Transform2D>({});
    placeBefore(parts.icon, parts.label);
  }
  parts.icon.remove<Hidden>();
  parts.icon.set<LayoutItem>({SizeRule::fixed(size), SizeRule::fixed(size)});
  const TreeIcon& icon = tree.icons[static_cast<std::size_t>(index)];
  parts.icon.set<PathVisual>(iconVisual(icon, size, color.value_or(icon.color.value_or(themeColor))));
  markLayoutDirty(row);
}

}  // namespace

bool treeExpanded(const TreeView& tree, std::uint64_t key) { return std::ranges::contains(tree.expanded, key); }

void setTreeExpanded(flecs::entity tree, std::uint64_t key, bool expanded) {
  TreeView& t = tree.ensure<TreeView>();
  if (expanded) {
    // The item and its ancestors, so that it is shown.
    if (const std::optional<std::size_t> index = indexOf(t, key)) {
      for (std::optional<std::size_t> p = parentOf(t.items, *index); p; p = parentOf(t.items, *p)) {
        if (!treeExpanded(t, t.items[*p].key)) {
          t.expanded.push_back(t.items[*p].key);
        }
      }
    }
    if (!treeExpanded(t, key)) {
      t.expanded.push_back(key);
    }
  } else {
    std::erase(t.expanded, key);
  }
  tree.modified<TreeView>();
}

flecs::entity treeRow(flecs::entity tree, std::uint64_t key) { return rowOf(tree, key); }

bool moveTreeItem(flecs::entity tree, std::uint64_t key, std::uint64_t target, TreeDropPlace place) {
  TreeView& t = tree.ensure<TreeView>();
  const std::optional<std::size_t> from = indexOf(t, key);
  const std::optional<std::size_t> onto = indexOf(t, target);
  if (!from || !onto || *from == *onto || isInside(t.items, *onto, *from)) {
    return false;
  }
  // The item and its subtree (the items after it that are deeper).
  const auto subtreeEnd = [&](std::size_t i) {
    std::size_t end = i + 1;
    while (end < t.items.size() && t.items[end].depth > t.items[i].depth) {
      ++end;
    }
    return end;
  };
  const auto first = t.items.begin() + static_cast<std::ptrdiff_t>(*from);
  std::vector<TreeItem> moved(first, t.items.begin() + static_cast<std::ptrdiff_t>(subtreeEnd(*from)));
  t.items.erase(first, first + static_cast<std::ptrdiff_t>(moved.size()));
  const std::size_t there = *indexOf(t, target);
  const int depth = t.items[there].depth + (place == TreeDropPlace::Inside ? 1 : 0);
  const std::size_t at = place == TreeDropPlace::Before ? there : subtreeEnd(there);
  const int shift = depth - moved.front().depth;
  for (TreeItem& item : moved) {
    item.depth += shift;
  }
  t.items.insert(t.items.begin() + static_cast<std::ptrdiff_t>(at), moved.begin(), moved.end());
  tree.modified<TreeView>();
  return true;
}

namespace detail {

void setUpTreeView(flecs::entity tree) {
  if (!tree.has<LayoutContainer>()) {
    tree.set<LayoutContainer>({.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch});
  }
  // The rows' color behind them, so their rounded corners leave no seams.
  if (!tree.has<BoxVisual>()) {
    tree.set<BoxVisual>({});
    styleBox(tree, std::nullopt, ThemeColor::Surface, false);
    styleCorners(tree, ThemeRadius::Control);
  }
  // Added now: placing rows adds it otherwise, which would move the tree to another table
  // while its TreeView is read.
  tree.add(flecs::OrderedChildren);
  tree.set<TreeViewSeen>({});  // now, for the same reason
  tree.set<TreeDrag>({});
  tree.add<TreeViewReady>();
  tree.observe<KeyInput>([](flecs::entity self, KeyInput& input) { onTreeKey(self, input); });
  tree.observe<TextInput>([](flecs::entity self, TextInput& input) { onTreeText(self, input); });
}

void updateTreeView(flecs::entity tree) {
  // The drop marker of a draggable tree, made here (handlers cannot build it at once).
  if (tree.get<TreeView>().draggable && !tree.get<TreeDrag>().marker.is_alive()) {
    tree.ensure<TreeDrag>().marker = tree.world()
                                         .entity()
                                         .child_of(tree)
                                         .add<WidgetPart>()
                                         .add<TreeDropMarker>()
                                         .add<Floating>()
                                         .add<Hidden>()
                                         .set<Transform2D>({})
                                         .set<BoxVisual>({.pivot = {0.0F, 0.0F}});
    tree.modified<TreeDrag>();
  }
  const TreeView& t = tree.get<TreeView>();
  std::vector<flecs::entity> existing;
  std::vector<flecs::entity> spacers;
  tree.children([&](flecs::entity child) {
    if (child.has<TreeRow>()) {
      existing.push_back(child);
    } else if (child.has<TreeSpacer>()) {
      spacers.push_back(child);
    }
  });
  const float size = treeTextSize(tree, t.size);
  const TreeViewSeen* seen = tree.try_get<TreeViewSeen>();
  float rowHeight = seen != nullptr && seen->size == size ? seen->rowHeight : 0.0F;
  if (rowHeight <= 0.0F) {
    rowHeight = measuredRowHeight(existing);
  }
  const SlotRange slots = slotsInView(tree, rowHeight);
  const glm::vec4 iconColor = t.icons.empty() ? glm::vec4{0.0F} : themeOf(tree.world())[ThemeColor::TextDim];
  const glm::vec4 selectedColor = t.icons.empty() ? glm::vec4{0.0F} : themeOf(tree.world())[ThemeColor::TextOnAccent];
  const bool restyleIcons =
      seen == nullptr || seen->icons != t.icons || seen->size != size || seen->iconColor != iconColor ||
      seen->selectedColor != selectedColor;
  if (seen != nullptr && seen->rows == existing.size() && seen->items == t.items && seen->expanded == t.expanded &&
      seen->selected == t.selected && seen->size == size && seen->indent == t.indent && !t.pendingFocus && !restyleIcons &&
      seen->slots == slots && seen->rowHeight == rowHeight) {
    return;
  }
  PLUM_ZONE_SCOPED_N("Tree rows");
  // Whether the selection changed since the last build (seen points into storage that the
  // rebuild below may move).
  const bool newSelection = seen == nullptr || seen->selected != t.selected;
  const MenuRowStyle style{.size = size};
  const std::vector<std::size_t> shown = visibleItems(t);
  const auto count = static_cast<std::ptrdiff_t>(shown.size());

  // Which visible items get rows: the slots in view, and always the selected item, the one
  // focus moves to and the focused one (they may be scrolled away: focus and the Tab stop
  // stay on rows that exist).
  std::vector<bool> made(shown.size(), slots.end < 0);
  if (slots.end >= 0) {
    for (std::ptrdiff_t s = slots.first; s < std::min(slots.end, count); ++s) {
      made[static_cast<std::size_t>(s)] = true;
    }
    std::unordered_set<std::uint64_t> kept;
    if (t.selected) {
      kept.insert(*t.selected);
    }
    if (t.pendingFocus) {
      kept.insert(*t.pendingFocus);
    }
    for (const flecs::entity row : existing) {
      if (row.has<Focused>()) {
        kept.insert(row.get<TreeRow>().key);
      }
    }
    for (std::size_t s = 0; s < shown.size() && !kept.empty(); ++s) {
      if (kept.erase(t.items[shown[s]].key) > 0) {
        made[s] = true;
      }
    }
  }

  // Rows are kept per key. In a virtualized tree, rows of items no longer made are used for
  // new ones (fewer entities made and deleted while scrolling), except a focused row.
  std::unordered_map<std::uint64_t, flecs::entity> byKey;
  for (const flecs::entity row : existing) {
    byKey.emplace(row.get<TreeRow>().key, row);
  }
  std::vector<flecs::entity> spare;
  if (slots.end >= 0) {
    std::unordered_set<std::uint64_t> needed;
    for (std::size_t s = 0; s < shown.size(); ++s) {
      if (made[s]) {
        needed.insert(t.items[shown[s]].key);
      }
    }
    for (auto it = byKey.begin(); it != byKey.end();) {
      if (!needed.contains(it->first) && !it->second.has<Focused>()) {
        spare.push_back(it->second);
        it = byKey.erase(it);
      } else {
        ++it;
      }
    }
  }

  const LayoutContainer* layout = tree.try_get<LayoutContainer>();
  const float gap = layout != nullptr ? layout->gap : 0.0F;
  std::vector<flecs::entity> children;  // rows and spacers in order
  std::vector<flecs::entity> rows;
  std::size_t usedSpacers = 0;
  std::ptrdiff_t skipped = 0;  // slots without rows since the last row
  const auto addSpacer = [&] {
    if (skipped == 0) {
      return;
    }
    const flecs::entity spacer = usedSpacers < spacers.size() ? spacers[usedSpacers] : makeSpacer(tree);
    ++usedSpacers;
    const float height = (static_cast<float>(skipped) * rowHeight) + (static_cast<float>(skipped - 1) * gap);
    if (spacer.get<LayoutItem>().height.value != height) {
      spacer.ensure<LayoutItem>().height = SizeRule::fixed(height);
      spacer.modified<LayoutItem>();
      markLayoutDirty(spacer);
    }
    children.push_back(spacer);
    skipped = 0;
  };
  rows.reserve(shown.size());
  for (std::size_t s = 0; s < shown.size(); ++s) {
    if (!made[s]) {
      ++skipped;
      continue;
    }
    addSpacer();
    const std::size_t i = shown[s];
    const TreeItem& item = t.items[i];
    flecs::entity row;
    if (const auto found = byKey.find(item.key); found != byKey.end()) {
      row = found->second;
      byKey.erase(found);
    } else if (!spare.empty()) {
      row = spare.back();
      spare.pop_back();
    } else {
      row = makeRow(tree, item.key, size);
      styleMenuRow(row, false, true, style);
    }
    rows.push_back(row);
    children.push_back(row);
    if (const TreeRow& r = row.get<TreeRow>(); r.key != item.key || r.index != static_cast<int>(i)) {
      row.set<TreeRow>({item.key, static_cast<int>(i)});
    }
    const TreeRowParts before = row.get<TreeRowParts>();
    TreeRowParts parts = before;
    if (parts.depth != item.depth) {
      row.ensure<LayoutContainer>().padding.x = kRowLeft + (static_cast<float>(item.depth) * t.indent);
      markLayoutDirty(row);
      parts.depth = item.depth;
    }
    setLabel(parts.arrow, !hasChildrenAt(t.items, i) ? std::string{}
                          : treeExpanded(t, item.key) ? std::string{kExpandedArrow}
                                                      : std::string{kCollapsedArrow});
    setLabel(parts.label, item.label);
    const bool selected = t.selected == item.key;
    // On the selected row's accent color its own might not be seen.
    showIcon(row, parts, t, item.icon, size, selected ? std::optional{selectedColor} : std::nullopt, iconColor,
             restyleIcons || parts.selected != selected);
    if (parts.selected != selected) {
      styleMenuRow(row, selected, true, style);
      parts.selected = selected;
    }
    if (parts.icon != before.icon || parts.shownIcon != before.shownIcon || parts.depth != before.depth ||
        parts.selected != before.selected) {
      row.set<TreeRowParts>(parts);
    }
  }
  addSpacer();
  std::vector<flecs::entity> removed;
  bool focusLost = false;
  for (const auto& [key, row] : byKey) {
    focusLost = focusLost || row.has<Focused>();
    removed.push_back(row);
  }
  removed.insert(removed.end(), spare.begin(), spare.end());
  removed.insert(removed.end(), spacers.begin() + static_cast<std::ptrdiff_t>(std::min(usedSpacers, spacers.size())),
                 spacers.end());
  // One Tab stop: the selected row, else the first.
  flecs::entity stop = rows.empty() ? flecs::entity{} : rows.front();
  for (const flecs::entity row : rows) {
    if (t.selected == row.get<TreeRow>().key) {
      stop = row;
    }
  }
  for (const flecs::entity row : rows) {
    if ((row == stop) == row.has<OutOfTabOrder>()) {
      row == stop ? row.remove<OutOfTabOrder>() : row.add<OutOfTabOrder>();
    }
  }
  // Focus stays in the tree when its row goes (an ancestor collapsed from code, items
  // removed): on the Tab stop.
  if (focusLost && stop.is_valid()) {
    requestFocus(tree.world(), stop);
  }
  if (t.pendingFocus) {
    for (const flecs::entity row : rows) {
      if (row.get<TreeRow>().key == *t.pendingFocus) {
        requestFocus(tree.world(), row);
      }
    }
  }
  // A selection made from code (not by keys or clicks, which focus its row: focus reveals
  // it) is scrolled into view, also when the tree is built with one.
  if (t.selected && !t.pendingFocus && newSelection) {
    for (const flecs::entity row : rows) {
      if (row.get<TreeRow>().key == *t.selected && !row.has<Focused>()) {
        scrollIntoView(row);
      }
    }
  }
  // Asked for once: a row that is not shown is not focused later.
  tree.ensure<TreeView>().pendingFocus.reset();
  tree.ensure<TreeViewSeen>() = TreeViewSeen{.items = t.items, .expanded = t.expanded, .selected = t.selected,
                                             .icons = t.icons, .iconColor = iconColor, .selectedColor = selectedColor,
                                             .size = size, .indent = t.indent, .rows = rows.size(),
                                             .slots = slots, .rowHeight = rowHeight};
  placeRows(tree, children, removed);
}

}  // namespace detail

}  // namespace plum
