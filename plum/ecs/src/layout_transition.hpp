// SPDX-License-Identifier: MPL-2.0
// Children of containers with a LayoutTransition that are shown on their way to the place and size
// layout gave them (docs/ALGORITHMS.md, "Layout transitions"). Transform2D::position and
// LayoutRect::size are always the last ones; what is kept here is how far from them a child is
// still seen.
#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

namespace plum::detail {

struct LayoutTransitions {
  /// A child, and where it was in its container and how large, when it was last looked at.
  struct Child {
    flecs::entity_t id{0};
    glm::vec2 place{0.0F};
    glm::vec2 size{0.0F};
  };
  /// A container with the component, as it was when it was last looked at.
  struct Container {
    bool known{false};        // laid out and not hidden: `children` tell where they were
    std::uint64_t layout{0};  // the last layout that measured it
    glm::vec2 given{0.0F};    // the size it got (see sizesOf in the .cpp)
    glm::vec2 content{0.0F};  // the size its content needed
    glm::vec2 scrolled{0.0F};
    glm::vec2 viewport{0.0F};  // of its window
    float scale{0.0F};
    std::vector<Child> children;  // in their order
    std::uint64_t round{0};
  };
  /// A child on its way.
  struct Offset {
    flecs::entity_t container{0};
    glm::vec2 from{0.0F};  // from its place, when the move began
    glm::vec2 now{0.0F};
    glm::vec2 sizeFrom{0.0F};  // from its size
    glm::vec2 sizeNow{0.0F};
    double start{0.0};
    bool text{false};  // it has one of its own
    bool hugsText{false};  // and is as wide as it: else the text is aligned in the size that is seen
    bool textStands{false};  // that text is in its last place at once, as the entity's right edge or middle is
    std::uint64_t round{0};

    /// How large it is seen; `size`: its LayoutRect's.
    [[nodiscard]] glm::vec2 seen(glm::vec2 size) const { return glm::max(size + sizeNow, glm::vec2{0.0F}); }
  };

  std::unordered_map<flecs::entity_t, Container> containers;  // all that have the component
  std::unordered_map<flecs::entity_t, Offset> offsets;        // by child; empty: nothing moves
  bool look{false};           // look at the containers although nothing was laid out
  bool skip{false};           // skipLayoutTransitions(): what the next look finds is in place at once
  std::uint64_t laidOut{0};   // LayoutCacheStats::laidOut when they were last looked at
  std::uint64_t round{0};     // counts the looks: what the last one did not come by is dropped

  [[nodiscard]] glm::vec2 offsetOf(flecs::entity_t child) const {
    const auto found = offsets.find(child);
    return found != offsets.end() ? found->second.now : glm::vec2{0.0F};
  }
  /// The child's, while it is seen with another size than its own; else null.
  [[nodiscard]] const Offset* resizing(flecs::entity_t child) const {
    const auto found = offsets.find(child);
    return found != offsets.end() && found->second.sizeNow != glm::vec2{0.0F} ? &found->second : nullptr;
  }
};

/// Holds the world's (a singleton; observers hold it too).
struct LayoutTransitionsRef {
  std::shared_ptr<LayoutTransitions> all;
};

/// The world's transitions while something is on its way, else null.
[[nodiscard]] const LayoutTransitions* runningTransitions(const flecs::world& world);

/// resizing() where something may be on its way.
[[nodiscard]] inline const LayoutTransitions::Offset* resizing(const LayoutTransitions* moving, flecs::entity entity) {
  return moving != nullptr ? moving->resizing(entity.id()) : nullptr;
}

/// How far from its place `child` is shown (in its parent's coordinates).
[[nodiscard]] glm::vec2 layoutOffset(flecs::entity child);

/// A drag begins: the child is where the drag puts it.
void stopLayoutTransition(flecs::entity child);
/// The drag lets go of it here: from here it eases to its place.
void easeFromHere(flecs::entity child);
/// The entity stands for something else from now on (a reused row): its next place is its first.
void forgetLayoutPlace(flecs::entity child);
/// The children of `container` and of what is around it up to `scroller` get other places, and the
/// scroll offset makes up for it: what the next layout does to them is no move. (Rows above the
/// view that turn out higher than expected.)
void keepLayoutPlaces(flecs::entity container, flecs::entity scroller);

/// `entity`'s coordinates to those of `ancestor` when everything has arrived.
[[nodiscard]] glm::mat3 settledTransform(flecs::entity entity, flecs::entity ancestor);

void registerLayoutTransitions(const flecs::world& world);

}  // namespace plum::detail
