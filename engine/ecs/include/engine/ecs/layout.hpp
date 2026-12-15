#pragma once

#include <cstdint>
#include <limits>

#include <flecs.h>
#include <glm/glm.hpp>

#include "engine/render/renderer.hpp"

namespace engine {

/// How a layout item sizes itself along one axis.
struct SizeRule {
  enum class Kind : std::uint8_t { Fit, Fixed, Grow };
  Kind kind{Kind::Fit};
  float value{0.0F};  // pixels for Fixed, weight for Grow

  /// The content's size: measured text, the image's size, a container's children.
  static constexpr SizeRule fit() { return {Kind::Fit, 0.0F}; }
  static constexpr SizeRule fixed(float pixels) { return {Kind::Fixed, pixels}; }
  /// Content size plus a share of the leftover space, in proportion to `weight`. Across
  /// the container's direction it fills the container (like align Stretch).
  static constexpr SizeRule grow(float weight = 1.0F) { return {Kind::Grow, weight}; }
};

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
};

enum class LayoutDirection : std::uint8_t { Row, Column };
/// Placement across the direction (vertical in a row, horizontal in a column).
enum class LayoutAlign : std::uint8_t { Start, Center, End, Stretch };
/// Placement of the items along the direction when none of them grows.
enum class LayoutJustify : std::uint8_t { Start, Center, End, SpaceBetween };

/// Arranges its children in scene (creation) order, one after another: every child with a
/// Transform2D (which visuals, LayoutItem and LayoutContainer bring along), except Floating
/// and Hidden ones. Floating children keep their own Transform2D.
struct LayoutContainer {
  LayoutDirection direction{LayoutDirection::Column};
  glm::vec4 padding{0.0F};  // left, top, right, bottom
  float gap{0.0F};
  LayoutAlign align{LayoutAlign::Start};
  LayoutJustify justify{LayoutJustify::Start};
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

/// Whether `child` is laid out by its parent's LayoutContainer: it has a Transform2D or a
/// LayoutItem, and is neither Floating nor Hidden.
[[nodiscard]] bool isLayoutItem(flecs::entity child);

/// The child's LayoutItem, or the default one (fit x fit) when it has none.
[[nodiscard]] const LayoutItem& layoutItemOf(flecs::entity child);

/// Registers the layout components. LayoutItem and LayoutContainer bring a Transform2D
/// along (flecs With), so laid-out entities need none of their own.
void registerLayoutComponents(flecs::world& world);

/// Lays out the tree under `root`, which must have a LayoutContainer. The root's size
/// comes from its LayoutItem if it has one (Grow fills `available`), otherwise it is
/// `available`. Writes Transform2D::position (rounded to whole physical pixels, using the
/// renderer's content scale; rotation and scale are kept) and LayoutRect for every item, and LayoutRect for the root. Text is measured
/// with the fonts known to `renderer`. Call before updateWorldTransforms().
void updateLayout(flecs::entity root, glm::vec2 available, const IRenderer& renderer);

}  // namespace engine
