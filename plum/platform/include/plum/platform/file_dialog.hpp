// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace plum {

class IWindow;

/// What a file dialog is for.
enum class FileDialogKind : std::uint8_t {
  Open,         // one file that exists
  OpenSeveral,  // one or more files that exist
  Save,         // where to write a file; the system asks before an existing one is chosen
  Folder,       // one folder that exists
};

/// One choice of what the dialog lists.
struct FileFilter {
  std::string name;  // "Pictures"
  /// "png", without the dot, in either case; empty: every file.
  std::vector<std::string> extensions;
};

struct FileDialogOptions {
  std::string title{};  // empty: the system's own words
  /// The first one is chosen at the start; none: every file. macOS lists what any of them
  /// takes, as its dialogs have no choice.
  std::vector<FileFilter> filters{};
  std::filesystem::path folder{};  // where it starts; empty: where the system thinks best
  std::string suggestedName{};     // Save: the file's name at the start
  /// The window it belongs to: the dialog stays above it (macOS: slides out of its title bar)
  /// and closes with it. Null: a window on its own.
  const IWindow* owner{nullptr};
};

enum class FileDialogOutcome : std::uint8_t {
  Chosen,
  Cancelled,    // by the user, by cancel(), or because the owner window went
  Busy,         // another dialog of the program was still open; that one stays
  Unavailable,  // there is none here: see FileDialogResult::message
};

struct FileDialogResult {
  FileDialogOutcome outcome{FileDialogOutcome::Cancelled};
  /// Chosen: at least one, absolute; exactly one except for OpenSeveral. The names come from
  /// elsewhere: show them with pathText(), open them with openFile() (core/file.hpp).
  std::vector<std::filesystem::path> paths{};
  std::string message{};  // Unavailable: why, for a log or a person

  [[nodiscard]] bool chosen() const { return outcome == FileDialogOutcome::Chosen; }
};

using FileDialogCallback = std::function<void(const FileDialogResult&)>;

/// The system's dialogs for choosing files and folders. They do not block: frames go on, and
/// the callback gets the result later, on the UI thread at the start of a frame (UiPoster).
/// Connect it first: `ui.setFileDialogs(dialogs)`.
///
/// The callback is called exactly once per dialog, never before open() and the others return.
/// It is not called when the program ends first. One dialog at a time for the whole program; the next one may be
/// opened from the callback. The owner's own input may go on meanwhile (Linux), so do not
/// count on a program standing still.
///
/// In a browser: open() and openSeveral() work only as the answer to a click or a key press,
/// and give copies of the files in the page's own file system. save() asks nothing; it gives a
/// path there at once, and what the callback has written to it by its end is downloaded.
/// There are no folders to choose.
class IFileDialogs {
 public:
  virtual ~IFileDialogs() = default;

  /// Whether dialogs of this kind can be there at all (a browser has none for folders). True
  /// is no promise: a Linux desktop may lack every program for it.
  [[nodiscard]] virtual bool supports(FileDialogKind kind) const = 0;
  virtual void show(FileDialogKind kind, const FileDialogOptions& options, FileDialogCallback callback) = 0;
  /// Whether one is open (until just before its callback).
  [[nodiscard]] virtual bool isOpen() const = 0;
  /// Closes the open dialog; its callback gets Cancelled.
  virtual void cancel() = 0;

  void open(const FileDialogOptions& options, FileDialogCallback callback) {
    show(FileDialogKind::Open, options, std::move(callback));
  }
  void openSeveral(const FileDialogOptions& options, FileDialogCallback callback) {
    show(FileDialogKind::OpenSeveral, options, std::move(callback));
  }
  void save(const FileDialogOptions& options, FileDialogCallback callback) {
    show(FileDialogKind::Save, options, std::move(callback));
  }
  void chooseFolder(const FileDialogOptions& options, FileDialogCallback callback) {
    show(FileDialogKind::Folder, options, std::move(callback));
  }

  /// How results get to the UI thread: a function that runs its argument there, callable from
  /// any thread. UiSystem::setFileDialogs() sets it. Without one every dialog is Unavailable.
  using Post = std::function<void(std::function<void()>)>;
  virtual void setPost(Post post) = 0;
};

}  // namespace plum
