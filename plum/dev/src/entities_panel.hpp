// SPDX-License-Identifier: MPL-2.0
#pragma once

// The Inspector's Entities panel: the application's entities as a tree (entity_tree.hpp),
// rebuilt after each of its updates, with a filter and the selection.

#include <cstdint>
#include <string>
#include <vector>

#include <flecs.h>

#include "entity_tree.hpp"
#include "inspector_state.hpp"

namespace plum::dev {

/// Lives as long as the Inspector; its widgets as long as the Inspector's window.
class EntitiesPanel {
 public:
  explicit EntitiesPanel(InspectorState& state) : state_(state) {}
  EntitiesPanel(const EntitiesPanel&) = delete;  // its handlers point here
  EntitiesPanel& operator=(const EntitiesPanel&) = delete;

  /// Builds the panel in `page`, with what was expanded when it last closed.
  void open(flecs::entity page, float textSize);
  /// Before its entities go: remembers what is expanded.
  void keepExpanded();
  void close();

  /// Rebuilds the tree's items from the application's world (expanded entities only; with
  /// a filter, every match). Changes the TreeView only when something differs.
  void refresh();
  /// Whether the next refresh opens the ancestors of what is selected (it was selected elsewhere).
  void revealSelection(bool reveal) { reveal_ = reveal; }

  /// A line above the tree, about what could not be done ("": none).
  void say(const std::string& text) const;

  [[nodiscard]] flecs::entity page() const { return page_; }
  [[nodiscard]] flecs::entity tree() const { return tree_; }
  [[nodiscard]] flecs::entity scroll() const { return scroll_; }

 private:
  void setFilterText(const std::string& text);
  [[nodiscard]] std::vector<flecs::entity> roots() const;
  void showCount() const;

  InspectorState& state_;
  flecs::entity page_;
  flecs::entity scroll_;
  flecs::entity tree_;
  flecs::entity status_;
  flecs::entity count_;  // how many scene entities the application has
  EntityTreeFilter filter_;
  bool reveal_{false};
  bool expandRoots_{false};    // opened without kept expansion: expand the top entities
  bool expandMatches_{false};  // the filter text changed: expand the paths to its matches
  std::vector<std::uint64_t> unfilteredExpanded_;  // expanded before the filter text was typed
  std::vector<std::uint64_t> keptExpanded_;        // expanded when the window last closed
};

}  // namespace plum::dev
