// SPDX-License-Identifier: MPL-2.0
// What layout keeps per entity between layouts, so that a change lays out only the subtrees
// it touches (internal to layout.cpp and layout_cache.cpp).
#pragma once

#include <flecs.h>

#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <unordered_map>
#include <vector>

#include "plum/render/renderer.hpp"

namespace plum::detail {

/// What a grid's measure found per column: the widest cell and the widest cell minimum.
struct GridColumns {
  std::vector<float> widths;
  std::vector<float> minimums;
};

/// The sizes one measure pass found for an entity.
struct MeasuredSizes {
  bool valid{false};
  glm::vec2 preferred{0.0F};
  glm::vec2 content{0.0F};  // before Fixed sizes override
  glm::vec2 minimum{0.0F};
  glm::vec2 minimumAlong{0.0F};  // the same along its container's direction (in a grid both ways):
                                 // with LayoutItem::shrink 0 the preferred size
  glm::vec2 maximum{0.0F};
  glm::vec2 autoMinimum{0.0F};
  std::unique_ptr<GridColumns> grid;
};

/// One entity's results. Layout is a function of the inputs alone: sizes with nothing known
/// about widths (pass 0) and, where something in the subtree wraps, sizes for the widths
/// pass 0 led to (pass 1). Both are kept, so a partial layout gives what a full one does.
struct LayoutNode {
  std::array<MeasuredSizes, 2> measured;
  std::uint64_t layout{0};  // the layout that measured pass 0
  bool wraps{false};        // wrapping text or a wrapping container in the subtree
  bool pins{false};         // it has pinned items (PartLayout)
  bool transient{false};    // a font was missing in the subtree: good for this layout only
  // Pass 0's arrange (only where something wraps; writes no components).
  bool trialArranged{false};
  glm::vec2 trialSize{0.0F};
  float trialWidth{-1.0F};  // wrapping text: the width it got
  float trialMain{-1.0F};   // wrapping container: the inner size along
  // The last arrange that wrote components.
  bool arranged{false};
  glm::vec2 size{0.0F};

  void invalidate() {
    measured[0].valid = measured[1].valid = false;
    trialArranged = arranged = false;
  }
};

class LayoutStore {
 public:
  LayoutNode& node(flecs::entity_t entity) { return nodes_[entity]; }
  [[nodiscard]] const LayoutNode* find(flecs::entity_t entity) const {
    const auto it = nodes_.find(entity);
    return it != nodes_.end() ? &it->second : nullptr;
  }
  [[nodiscard]] std::size_t size() const { return nodes_.size(); }

  /// The entity's results no longer hold. While a layout runs (its own writes can trigger
  /// observers), this waits for its end: the layout works with references to the nodes.
  void invalidate(flecs::entity_t entity) {
    if (running_) {
      invalidateLater_.push_back(entity);
    } else if (const auto it = nodes_.find(entity); it != nodes_.end()) {
      it->second.invalidate();
    }
  }
  void erase(flecs::entity_t entity) {
    if (running_) {
      eraseLater_.push_back(entity);
    } else {
      nodes_.erase(entity);
    }
  }

  /// The running layout's number; entities measured and arranged by it.
  std::uint64_t layout{0};
  std::uint64_t measured{0};
  std::uint64_t arranged{0};

  class Running {
   public:
    explicit Running(LayoutStore& store) : store_(store), outer_(store.running_) {
      store_.running_ = true;
      ++store_.layout;
      store_.measured = store_.arranged = 0;
    }
    ~Running() {
      store_.running_ = outer_;
      if (!outer_) {
        for (const flecs::entity_t e : store_.invalidateLater_) {
          if (const auto it = store_.nodes_.find(e); it != store_.nodes_.end()) {
            it->second.invalidate();
          }
        }
        for (const flecs::entity_t e : store_.eraseLater_) {
          store_.nodes_.erase(e);
        }
        store_.invalidateLater_.clear();
        store_.eraseLater_.clear();
      }
    }
    Running(const Running&) = delete;
    Running& operator=(const Running&) = delete;

   private:
    LayoutStore& store_;
    bool outer_;
  };

 private:
  std::unordered_map<flecs::entity_t, LayoutNode> nodes_;  // references stay valid on insert
  std::vector<flecs::entity_t> invalidateLater_;
  std::vector<flecs::entity_t> eraseLater_;
  bool running_{false};
};

/// Lays `root` out, reusing what `store` holds for subtrees that did not change.
void layOut(flecs::entity root, glm::vec2 available, const IRenderer& renderer, LayoutStore& store);

/// Drops what the world keeps for `root`, everything it lays out and its ancestors.
void dropKeptLayout(flecs::entity root);

}  // namespace plum::detail
