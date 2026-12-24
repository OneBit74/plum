// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/render/renderer.hpp"

namespace plum {

/// How a layout item sizes itself along one axis.
struct SizeRule {
  enum class Kind : std::uint8_t { Fit, Fixed, Grow, Percent };
  Kind kind{Kind::Fit};
  float value{0.0F};  // pixels for Fixed, weight for Grow, percent for Percent

  /// The content's size: measured text, the image's size, a container's children.
  static constexpr SizeRule fit() { return {Kind::Fit, 0.0F}; }
  static constexpr SizeRule fixed(float pixels) { return {Kind::Fixed, pixels}; }
  /// Content size plus a share of the leftover space, in proportion to `weight`. Across
  /// the container's direction it fills the container (like align Stretch).
  static constexpr SizeRule grow(float weight = 1.0F) { return {Kind::Grow, weight}; }
  /// A share of the parent container's inner size (without its padding) on this axis:
  /// percent(50) is half of it (a layout root: of the available size). Like Fixed it does
  /// not grow, or stretch across; it shrinks like other items when the row is too full,
  /// and never below the content's automatic minimum unless minSize says so.
  static constexpr SizeRule percent(float percent) { return {Kind::Percent, percent}; }

  friend bool operator==(const SizeRule&, const SizeRule&) = default;
};

enum class LayoutDirection : std::uint8_t { Row, Column };
/// Placement across the direction (vertical in a row, horizontal in a column).
enum class LayoutAlign : std::uint8_t { Start, Center, End, Stretch };
/// Placement of the items along the direction when none of them grows.
enum class LayoutJustify : std::uint8_t { Start, Center, End, SpaceBetween };

/// How an entity takes part in its parent's layout. Children of a LayoutContainer are laid
/// out whether they have one or not (without one: fit x fit, shrink 1), unless they are
/// Floating or Hidden; set it to change the sizing rules.
///
/// When a container's items need more room than it has, they shrink along its direction
/// in proportion to `shrink` x their size, never below their minimum; across the direction
/// an item wider than the container is narrowed to it (down to its minimum). Fixed sizes
/// never shrink. Growing stops at `maxSize`; the rest goes to the other growing items.
struct LayoutItem {
  SizeRule width{};
  SizeRule height{};
  /// Smallest size per axis. Negative (default) = automatic: text and images keep their
  /// content size; text fields one em plus padding wide and their fit height; containers
  /// what their items' minimums need (only padding along an axis they scroll); boxes 0.
  glm::vec2 minSize{-1.0F};
  glm::vec2 maxSize{std::numeric_limits<float>::infinity()};
  float shrink{1.0F};  // weight for giving up space; 0 = never shrink below the fit size
  /// The space left over along the container's direction goes before this item, so it and
  /// the items after it sit at the end (CSS `margin-left: auto`): e.g. a toolbar's last
  /// buttons at the right without a spacer. Several pushed items share the space equally;
  /// it takes precedence over the container's justify. In a wrapping container it acts
  /// within the item's line.
  bool pushToEnd{false};
  /// Placement across the direction for this item only (CSS `align-self`; in a grid: within
  /// its row); unset: the container's `align`.
  std::optional<LayoutAlign> alignSelf{};

  friend bool operator==(const LayoutItem&, const LayoutItem&) = default;
};

/// Arranges its children in scene (creation) order, one after another: every child with a
/// Transform2D (which visuals, LayoutItem and LayoutContainer bring along), except Floating
/// and Hidden ones. Floating children keep their own Transform2D.
struct LayoutContainer {
  LayoutDirection direction{LayoutDirection::Column};
  glm::vec4 padding{0.0F};  // left, top, right, bottom
  float gap{0.0F};
  LayoutAlign align{LayoutAlign::Start};
  LayoutJustify justify{LayoutJustify::Start};
  /// Items that do not fit along the direction start a new line (CSS `flex-wrap: wrap`):
  /// a row continues below, a column to the right. Lines are `gap` apart and packed at the
  /// start; `align` places items within their line (Stretch: to the line's height), and
  /// grow, shrink and justify act per line. A wrapping row's height follows the width it
  /// gets, like wrapping text; it can get as narrow as its widest item.
  bool wrap{false};
  /// A grid when not empty: the children fill rows of `columns.size()` cells, left to right
  /// and top to bottom (`direction` and `wrap` are not used), `gap` apart both ways. Column
  /// widths follow their rule: fit = the widest cell, fixed, percent of the inner width,
  /// grow = the widest cell plus a share of the leftover by weight; without room, fit and
  /// grow columns shrink down to their cells' minimums. Each row is as tall as its tallest
  /// cell. Within a cell, `align` (or the item's `alignSelf`) places the item vertically
  /// and `justify` (Start, Center, End) horizontally; items with a grow width, or under
  /// Stretch, fill their cell's width. E.g. a form: columns {fit(), grow()} with captions
  /// and fields as alternating children.
  std::vector<SizeRule> columns{};

  friend bool operator==(const LayoutContainer&, const LayoutContainer&) = default;
};

/// Written by updateLayout(): the size of the entity's rectangle, whose top-left corner is
/// the entity's origin. Entities with one draw their box or image filling it (ignoring
/// BoxVisual/ImageVisual size and pivot) and start their text at the first baseline.
struct LayoutRect {
  glm::vec2 size{0.0F};
  /// The smallest size the content can take (the automatic minimum, see
  /// LayoutItem::minSize), whatever the item's own rules say; e.g. to stop a resize handle.
  glm::vec2 contentMin{0.0F};
};

/// Tag: a child of a LayoutContainer that layout leaves alone (it keeps its own
/// Transform2D and takes no space), like CSS's `position: absolute`. The engine's own
/// overlays (focus ring, scrollbar tracks, resize grip, slider knob, dropdown popup) have it.
struct Floating {};

namespace detail {
/// On a widget's part that scrolls sideways: the width it asks for, instead of its content's
/// (which the widget made as wide as the room it got). Mark layout dirty when it changes.
struct PreferredWidth {
  float pixels{0.0F};
};
}  // namespace detail

/// Whether `child` is laid out by its parent's LayoutContainer: it has a Transform2D or a
/// LayoutItem, and is neither Floating nor Hidden.
[[nodiscard]] bool isLayoutItem(flecs::entity child);

/// The child's LayoutItem, or the default one (fit x fit) when it has none.
[[nodiscard]] const LayoutItem& layoutItemOf(flecs::entity child);

/// Registers the layout components. LayoutItem and LayoutContainer bring a Transform2D
/// along (flecs With), so laid-out entities need none of their own.
void registerLayoutComponents(const flecs::world& world);

/// Lays out the tree under `root`, which must have a LayoutContainer. The root's size
/// comes from its LayoutItem if it has one (Grow fills `available`), otherwise it is
/// `available`. Writes Transform2D::position (rounded to whole physical pixels, using the
/// renderer's content scale; rotation and scale are kept) and LayoutRect for every item, and LayoutRect for the root. Text is measured
/// with the fonts known to `renderer`. Always lays out everything. Call before updateWorldTransforms().
void updateLayout(flecs::entity root, glm::vec2 available, const IRenderer& renderer);

// --- Reusing layouts ---
//
// UiSystem lays a root out again only when something it depends on changed since the last
// time: a value layout reads (sizing rules, text and its size, font and features, image
// sizes, text field placeholders and rows, scroll offsets), the children it arranges
// (added, removed, reordered, Hidden, Floating, dragged), the available size or the
// display scale. Values are compared with what the last layout read, so changes made in
// place (entity.ensure<TextVisual>().text = ...) count too. Code that changes something
// else layout depends on calls markLayoutDirty().
//
// Within a root only the way from the root to what changed is laid out again, and what gets
// another size because of it: the results of other subtrees are kept.

/// On a layout root that updateLayoutIfChanged() laid out: when, and whether it must be
/// laid out again.
struct LayoutCache {
  bool dirty{true};
  glm::vec2 available{-1.0F};
  float contentScale{0.0F};
};

/// What the last layout read from an entity (written by updateLayoutIfChanged()).
struct LayoutInputs;

/// Settings and counters of layout reuse (a world singleton).
struct LayoutCacheStats {
  /// Lay every root out from scratch as well and count roots whose result differed from the
  /// reused or partly reused one (a change the cache missed), printing the first difference
  /// of each to stderr.
  /// For tests and debugging; costs a full layout. PLUM_VERIFY_LAYOUT=1 turns it on.
  bool verify{false};
  /// Verify without printing or counting in layoutMismatchesInProcess() (a test that
  /// provokes a mismatch on purpose).
  bool quiet{false};
  std::uint64_t laidOut{0};     // roots laid out
  std::uint64_t reused{0};      // roots whose layout was reused
  std::uint64_t mismatches{0};  // verify: layouts that differed from one from scratch
  std::uint64_t measured{0};    // entities measured in the roots laid out; the rest was reused
  std::uint64_t arranged{0};    // entities whose size was given and items placed, likewise
};

/// Mismatches verify found in this process, over all worlds (tests check it stays 0).
[[nodiscard]] std::uint64_t layoutMismatchesInProcess();

/// Marks `entity`, the containers around it and their layout root (the outermost
/// LayoutContainer it is laid out by, or the entity itself when it is a root) to be laid out
/// again. Mark the entity that changed: other subtrees of the root keep their results. Safe in observers and
/// event handlers.
void markLayoutDirty(flecs::entity entity);

/// Compares what each laid-out entity's last layout read with its components now, and
/// marks the roots of the ones that changed. Once per frame, before
/// updateLayoutIfChanged() (UiSystem::update does both).
void detectLayoutChanges(const flecs::world& world);

/// Lays `root` out when it is new, marked dirty, or `available` or the display scale
/// changed (reusing the results of unchanged subtrees); otherwise keeps the last result. Returns whether it laid out.
bool updateLayoutIfChanged(flecs::entity root, glm::vec2 available, const IRenderer& renderer);

}  // namespace plum
