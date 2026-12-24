// SPDX-License-Identifier: MPL-2.0
#pragma once

// The detail panel's rows below an entity's Behaviors: the parts their code asks for, each
// with a list of the parts there are. Choosing one writes an alias (Behaviors::aliases), so
// a template or a variant that calls its parts something else fits the code.

#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

#include "plum/core/undo.hpp"

namespace plum::dev {

class BehaviorPartRows {
 public:
  /// Choices go onto `history`; `writes` counts every change to the application's world.
  BehaviorPartRows(UndoStack& history, int& writes, float textSize);

  /// Forgets all rows (the caller deletes them); the next ones are for the Behaviors of
  /// `target`, an entity of the application's world, in the column `parent`.
  void reset(flecs::entity target, flecs::entity parent);
  /// Brings the rows up to the application's behaviors and parts. Outside events.
  void refresh();
  /// The list for the part `name` of a contract; invalid when there is none.
  [[nodiscard]] flecs::entity choice(std::string_view name) const;

 private:
  struct Wanted {
    std::string name;
    bool optional{false};
    bool operator==(const Wanted&) const = default;
  };
  struct Row {
    flecs::entity label;
    flecs::entity list;
    std::vector<std::string> paths;  // what the list offers after "by its name"
  };

  void build();
  void show(const Wanted& wanted, const Row& row) const;
  // Makes `path` the part `name` stands for (empty: the one of that name).
  void choose(const std::string& name, const std::string& path);

  UndoStack& history_;
  int& writes_;
  float size_;
  flecs::entity target_;
  flecs::entity parent_;
  flecs::entity box_;  // the rows
  std::vector<Wanted> wanted_;
  std::vector<std::string> paths_;
  std::vector<Row> rows_;  // one per wanted_
};

}  // namespace plum::dev
