// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <memory>
#include <utility>

#include "plum/core/undo.hpp"

namespace plum::dev {

/// An undo step of the Inspector: counts the application changes its undo and redo make.
class Counted final : public UndoCommand {
 public:
  Counted(std::unique_ptr<UndoCommand> inner, int& writes) : inner_(std::move(inner)), writes_(writes) {}
  void undo() override {
    inner_->undo();
    ++writes_;
  }
  void redo() override {
    inner_->redo();
    ++writes_;
  }
  bool absorb(UndoCommand& next) override {
    auto* counted = dynamic_cast<Counted*>(&next);
    return counted != nullptr && inner_->absorb(*counted->inner_);
  }

 private:
  std::unique_ptr<UndoCommand> inner_;
  int& writes_;
};

/// A Command made from `args`, counted in `writes`.
template <typename Command, typename... Args>
[[nodiscard]] std::unique_ptr<UndoCommand> counted(int& writes, Args&&... args) {
  return std::make_unique<Counted>(std::make_unique<Command>(std::forward<Args>(args)...), writes);
}

}  // namespace plum::dev
