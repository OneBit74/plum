// SPDX-License-Identifier: MPL-2.0
#pragma once

// File dialogs without a system behind them, for tests of code that opens some: the test
// sees what was asked for and answers in the user's place, at once and on its own thread.

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "plum/platform/file_dialog.hpp"

namespace plum::testing_support {

class FakeFileDialogs final : public plum::IFileDialogs {
 public:
  [[nodiscard]] bool supports(plum::FileDialogKind kind) const override {
    return kind != plum::FileDialogKind::Folder || folders;
  }
  void show(plum::FileDialogKind kind, const plum::FileDialogOptions& options,
            plum::FileDialogCallback callback) override {
    if (!supports(kind)) {
      callback({.outcome = plum::FileDialogOutcome::Unavailable, .message = "no such dialog"});
    } else if (pending_) {
      callback({.outcome = plum::FileDialogOutcome::Busy});
    } else {
      asked = kind;
      askedFor = options;
      pending_ = std::move(callback);
    }
  }
  [[nodiscard]] bool isOpen() const override { return pending_.has_value(); }
  void cancel() override { answer({.outcome = plum::FileDialogOutcome::Cancelled}); }
  void setPost(Post /*post*/) override {}

  /// The user chooses `paths`.
  void choose(std::vector<std::filesystem::path> paths) {
    answer({.outcome = plum::FileDialogOutcome::Chosen, .paths = std::move(paths)});
  }
  void answer(const plum::FileDialogResult& result) {
    if (pending_) {
      const plum::FileDialogCallback callback = *std::exchange(pending_, std::nullopt);
      callback(result);
    }
  }

  bool folders{true};                  // false: as in a browser
  std::optional<plum::FileDialogKind> asked;  // the last dialog
  plum::FileDialogOptions askedFor;

 private:
  std::optional<plum::FileDialogCallback> pending_;
};

}  // namespace plum::testing_support
