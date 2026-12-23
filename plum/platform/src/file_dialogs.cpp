// SPDX-License-Identifier: MPL-2.0
#include "file_dialogs.hpp"

#include <filesystem>
#include <system_error>
#include <utility>

namespace plum::detail {

// Everything here is the UI thread's, except the post function `done` calls.
struct FileDialogs::Open {
  FileDialogKind kind{};
  FileDialogCallback callback;
  const IWindow* owner{nullptr};
  std::unique_ptr<SystemDialog> dialog;
};

FileDialogs::FileDialogs(std::unique_ptr<ISystemDialogs> system)
    : system_(std::move(system)), self_(std::make_shared<FileDialogs*>(this)) {}

FileDialogs::~FileDialogs() = default;

void FileDialogs::show(FileDialogKind kind, const FileDialogOptions& options, FileDialogCallback callback) {
  if (!post_) {
    // Nothing would ever bring a result. The one case where the callback is called at once.
    callback({.outcome = FileDialogOutcome::Unavailable, .message = "file dialogs need UiSystem::setFileDialogs()"});
    return;
  }
  if (!system_->supports(kind)) {
    later(std::move(callback),
          {.outcome = FileDialogOutcome::Unavailable, .message = "this system has no such file dialog"});
    return;
  }
  if (open_ != nullptr) {
    later(std::move(callback), {.outcome = FileDialogOutcome::Busy});
    return;
  }
  const auto opened = std::make_shared<Open>();
  opened->kind = kind;
  opened->callback = std::move(callback);
  opened->owner = options.owner;
  open_ = opened;

  DialogRequest request{.kind = kind, .options = options};
  // A dialog cannot hang on a window that is hidden or minimized: nobody would see it.
  if (options.owner != nullptr && options.owner->isVisible()) {
    // Dialogs know owners of the platform's own kind only (Wayland's portal wants a name that
    // xdg-foreign gives).
    if (const NativeWindowHandle owner = options.owner->nativeHandle(); owner.kind == NativeWindowKind::Default) {
      request.owner = owner;
    }
  }
  request.options.owner = nullptr;
  if (!options.folder.empty()) {
    std::error_code failed;  // the dialog's program may have another current folder
    if (std::filesystem::path folder = std::filesystem::absolute(options.folder, failed); !failed) {
      request.options.folder = std::move(folder);
    }
  }
  // By way of the weak pointers: `done` may come after the dialog, or all of this, is gone.
  opened->dialog = system_->open(
      request, [post = post_, self = std::weak_ptr{self_}, open = std::weak_ptr{opened}](FileDialogResult result) {
        post([self, open, result = std::move(result)] {
          const std::shared_ptr<FileDialogs*> dialogs = self.lock();
          const std::shared_ptr<Open> finished = open.lock();
          if (dialogs != nullptr && finished != nullptr) {
            (*dialogs)->finish(finished, result);
          }
        });
      });
}

void FileDialogs::finish(const std::shared_ptr<Open>& dialog, const FileDialogResult& result) {
  if (open_ != dialog) {
    return;  // it was cancelled meanwhile
  }
  open_ = nullptr;
  dialog->dialog = nullptr;
  const std::weak_ptr<FileDialogs*> alive = self_;
  dialog->callback(result);
  if (!alive.expired()) {
    system_->delivered(dialog->kind, result);
  }
}

// Not from within the call that asked, whatever its answer is.
void FileDialogs::later(FileDialogCallback callback, FileDialogResult result) {
  post_([self = std::weak_ptr{self_}, callback = std::move(callback), result = std::move(result)] {
    if (!self.expired()) {
      callback(result);
    }
  });
}

void FileDialogs::cancel() {
  if (open_ == nullptr) {
    return;
  }
  const std::shared_ptr<Open> cancelled = std::exchange(open_, nullptr);
  cancelled->dialog = nullptr;  // closed now, not only when the callback runs: its owner may be about to go
  later(std::move(cancelled->callback), {.outcome = FileDialogOutcome::Cancelled});
}

void FileDialogs::windowGoes(const IWindow& window) {
  if (open_ != nullptr && open_->owner == &window) {
    cancel();
  }
}

void FileDialogs::end() {
  if (const std::shared_ptr<Open> ended = std::exchange(open_, nullptr); ended != nullptr) {
    ended->dialog = nullptr;
  }
  post_ = nullptr;
}

}  // namespace plum::detail
