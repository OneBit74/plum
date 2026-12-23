// SPDX-License-Identifier: MPL-2.0
// macOS: NSOpenPanel and NSSavePanel, as a sheet of the owner window or on their own. Neither
// runs an event loop of its own, so frames go on. Plain C++ through the Objective-C runtime,
// as in glfw_native.cpp.
#include "file_dialogs.hpp"

#include <memory>
#include <utility>

#include <objc/message.h>
#include <objc/runtime.h>

#include "plum/core/file.hpp"

namespace plum::detail {
namespace {

template <typename Result = void, typename... Args>
Result send(id object, const char* selector, Args... args) {
  return reinterpret_cast<Result (*)(id, SEL, Args...)>(objc_msgSend)(object, sel_registerName(selector), args...);
}
id type(const char* name) { return reinterpret_cast<id>(objc_getClass(name)); }
constexpr signed char kYes = 1;  // BOOL is a signed char or a bool, passed alike

// What is made meanwhile and belongs to nobody goes at the end.
class AutoreleasePool {
 public:
  AutoreleasePool() : pool_(send<id>(send<id>(type("NSAutoreleasePool"), "alloc"), "init")) {}
  AutoreleasePool(const AutoreleasePool&) = delete;
  AutoreleasePool& operator=(const AutoreleasePool&) = delete;
  ~AutoreleasePool() { send(pool_, "drain"); }

 private:
  id pool_;
};

// Null for text that is not UTF-8.
id string(const std::string& utf8) { return send<id>(type("NSString"), "stringWithUTF8String:", utf8.c_str()); }

id folderAddress(const std::filesystem::path& folder) {
  const id path = string(pathText(folder));
  return path != nullptr ? send<id>(type("NSURL"), "fileURLWithPath:isDirectory:", path, kYes) : nullptr;
}

// The types of every filter's files together; null: no filter, or one that takes every file.
id contentTypes(const std::vector<FileFilter>& filters) {
  const id types = send<id>(type("NSMutableArray"), "array");
  for (const FileFilter& filter : filters) {
    if (filter.extensions.empty()) {
      return nullptr;
    }
    for (const std::string& extension : filter.extensions) {
      const id name = string(extension.starts_with('.') ? extension.substr(1) : extension);
      if (const id found = name != nullptr ? send<id>(type("UTType"), "typeWithFilenameExtension:", name) : nullptr) {
        send(types, "addObject:", found);
      }
    }
  }
  return send<unsigned long>(types, "count") > 0 ? types : nullptr;
}

FileDialogResult resultOf(id panel, bool several) {
  FileDialogResult result{.outcome = FileDialogOutcome::Chosen};
  const auto add = [&result](id address) {
    if (const char* path = address != nullptr ? send<const char*>(address, "fileSystemRepresentation") : nullptr) {
      result.paths.push_back(pathFromText(path));
    }
  };
  if (several) {
    const id addresses = send<id>(panel, "URLs");
    for (unsigned long i = 0; i < send<unsigned long>(addresses, "count"); ++i) {
      add(send<id>(addresses, "objectAtIndex:", i));
    }
  } else {
    add(send<id>(panel, "URL"));
  }
  if (result.paths.empty()) {
    result = {.outcome = FileDialogOutcome::Unavailable, .message = "what was chosen is not a file"};
  }
  return result;
}

class CocoaDialog final : public SystemDialog {
 public:
  CocoaDialog(const DialogRequest& request, const ISystemDialogs::Done& done) : open_(std::make_shared<bool>(true)) {
    const AutoreleasePool pool;
    const FileDialogOptions& options = request.options;
    const bool save = request.kind == FileDialogKind::Save;
    const bool folder = request.kind == FileDialogKind::Folder;
    const bool several = request.kind == FileDialogKind::OpenSeveral;
    panel_ = send<id>(save ? send<id>(type("NSSavePanel"), "savePanel") : send<id>(type("NSOpenPanel"), "openPanel"), "retain");
    if (!save) {
      send(panel_, "setCanChooseFiles:", static_cast<signed char>(!folder));
      send(panel_, "setCanChooseDirectories:", static_cast<signed char>(folder));
      send(panel_, "setAllowsMultipleSelection:", static_cast<signed char>(several));
    }
    send(panel_, "setCanCreateDirectories:", static_cast<signed char>(save || folder));
    if (const id title = options.title.empty() ? nullptr : string(options.title)) {
      send(panel_, "setMessage:", title);  // sheets and newer panels show no title
      send(panel_, "setTitle:", title);
    }
    if (const id start = options.folder.empty() ? nullptr : folderAddress(options.folder)) {
      send(panel_, "setDirectoryURL:", start);
    }
    if (const id name = save && !options.suggestedName.empty() ? string(options.suggestedName) : nullptr) {
      send(panel_, "setNameFieldStringValue:", name);
    }
    if (const id types = folder ? nullptr : contentTypes(options.filters)) {
      send(panel_, "setAllowedContentTypes:", types);
    }
    // The block lives as long as AppKit needs it, also after this: it holds what it uses.
    const id panel = panel_;
    const std::shared_ptr<bool> waiting = open_;
    const ISystemDialogs::Done report = done;  // a block keeps the reference of a reference
    const auto finished = ^(long response) {
      constexpr long kOk = 1;  // NSModalResponseOK
      if (std::exchange(*waiting, false)) {
        report(response == kOk ? resultOf(panel, several) : FileDialogResult{.outcome = FileDialogOutcome::Cancelled});
      }
    };
    if (request.owner.window != nullptr) {
      send(panel_, "beginSheetModalForWindow:completionHandler:", static_cast<id>(request.owner.window), finished);
    } else {
      send(panel_, "beginWithCompletionHandler:", finished);
    }
  }
  ~CocoaDialog() override {
    const AutoreleasePool pool;
    if (std::exchange(*open_, false)) {
      send(panel_, "cancel:", static_cast<id>(nullptr));
    }
    send(panel_, "release");
  }

 private:
  id panel_{nullptr};
  std::shared_ptr<bool> open_;
};

class CocoaDialogs final : public ISystemDialogs {
 public:
  [[nodiscard]] bool supports(FileDialogKind /*kind*/) const override { return true; }
  [[nodiscard]] std::unique_ptr<SystemDialog> open(const DialogRequest& request, Done done) override {
    return std::make_unique<CocoaDialog>(request, done);
  }
};

}  // namespace

std::unique_ptr<ISystemDialogs> makeSystemDialogs() { return std::make_unique<CocoaDialogs>(); }

}  // namespace plum::detail
