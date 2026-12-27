// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>

#include "plum/ecs/undo.hpp"

namespace plum::dev {

/// The same field of several entities, changed together: one command, so that a drag or a
/// typed run stays one step (commands of a group do not merge with those of the next one).
class SeveralChange final : public UndoCommand {
 public:
  struct Values {
    flecs::entity entity;
    std::string before;
    std::string after;
  };
  SeveralChange(flecs::entity component, std::string path, std::vector<Values> values)
      : component_(component), path_(std::move(path)) {
    for (Values& v : values) {
      entities_.push_back(v.entity);
      changes_.push_back(std::make_unique<FieldChange>(v.entity, component_, path_, std::move(v.before), std::move(v.after)));
    }
  }
  void undo() override {
    for (const auto& change : changes_) {
      change->undo();
    }
  }
  void redo() override {
    for (const auto& change : changes_) {
      change->redo();
    }
  }
  bool absorb(UndoCommand& next) override {
    auto* later = dynamic_cast<SeveralChange*>(&next);
    if (later == nullptr || later->component_ != component_ || later->path_ != path_ || later->entities_ != entities_) {
      return false;
    }
    for (std::size_t i = 0; i < changes_.size(); ++i) {
      (void)changes_[i]->absorb(*later->changes_[i]);  // the same field of the same entity
    }
    return true;
  }

 private:
  flecs::entity component_;
  std::string path_;
  std::vector<flecs::entity> entities_;
  std::vector<std::unique_ptr<FieldChange>> changes_;
};

}  // namespace plum::dev
