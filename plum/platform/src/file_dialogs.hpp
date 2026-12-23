// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "plum/platform/file_dialog.hpp"
#include "plum/platform/window.hpp"

namespace plum::detail {

/// A dialog on the screen. Destroying it closes it, without a result.
class SystemDialog {
 public:
  SystemDialog() = default;
  SystemDialog(const SystemDialog&) = delete;
  SystemDialog& operator=(const SystemDialog&) = delete;
  virtual ~SystemDialog() = default;
};

struct DialogRequest {
  FileDialogKind kind{};
  FileDialogOptions options;     // `owner` is not to be used: it may go
  NativeWindowHandle owner{};    // empty: none, or one that is not shown
};

/// The system's side of FileDialogs, one per platform (file_dialog_<platform>.cpp).
class ISystemDialogs {
 public:
  using Done = std::function<void(FileDialogResult)>;

  virtual ~ISystemDialogs() = default;
  [[nodiscard]] virtual bool supports(FileDialogKind kind) const = 0;
  /// Opens a dialog. `done` may be called from any thread, also before this returns and after
  /// the dialog was destroyed; only the first call counts.
  [[nodiscard]] virtual std::unique_ptr<SystemDialog> open(const DialogRequest& request, Done done) = 0;
  /// After the program's callback had `result`.
  virtual void delivered(FileDialogKind /*kind*/, const FileDialogResult& /*result*/) {}
};

[[nodiscard]] std::unique_ptr<ISystemDialogs> makeSystemDialogs();

/// What all platforms have in common: one dialog at a time, its result once and on the UI
/// thread, its end with its owner.
class FileDialogs : public IFileDialogs {
 public:
  explicit FileDialogs(std::unique_ptr<ISystemDialogs> system);
  ~FileDialogs() override;
  FileDialogs(const FileDialogs&) = delete;
  FileDialogs& operator=(const FileDialogs&) = delete;

  [[nodiscard]] bool supports(FileDialogKind kind) const override { return system_->supports(kind); }
  void show(FileDialogKind kind, const FileDialogOptions& options, FileDialogCallback callback) override;
  [[nodiscard]] bool isOpen() const override { return open_ != nullptr; }
  void cancel() override;
  void setPost(Post post) override { post_ = std::move(post); }

  /// Call before `window` is destroyed.
  void windowGoes(const IWindow& window);
  /// The program ends: closes the open dialog without a result, and no other opens.
  void end();

 private:
  struct Open;

  void finish(const std::shared_ptr<Open>& dialog, const FileDialogResult& result);
  void later(FileDialogCallback callback, FileDialogResult result);

  std::unique_ptr<ISystemDialogs> system_;
  Post post_;
  std::shared_ptr<Open> open_;
  std::shared_ptr<FileDialogs*> self_;  // what is posted finds this through it, or that it is gone
};

}  // namespace plum::detail
