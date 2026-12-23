// SPDX-License-Identifier: MPL-2.0
// Browsers: an <input type="file"> for opening, whose files are copied into the page's file
// system, and a download of what the program wrote for saving.
#include "file_dialogs.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <utility>

#include <emscripten/emscripten.h>

#include "plum/core/file.hpp"
#include "web_files.hpp"

namespace {

using plum::detail::ISystemDialogs;

std::map<int, ISystemDialogs::Done>& waiting() {  // the open dialog, by its number
  static std::map<int, ISystemDialogs::Done> dialogs;
  return dialogs;
}

}  // namespace

extern "C" EMSCRIPTEN_KEEPALIVE void plum_file_dialog_ended(int number, int chosen) {
  std::vector<std::filesystem::path> paths = plum::detail::takeArrivedFiles();
  const auto dialog = waiting().find(number);
  if (dialog == waiting().end()) {
    return;
  }
  const ISystemDialogs::Done done = std::move(dialog->second);
  waiting().erase(dialog);
  if (chosen == 0) {
    done({.outcome = plum::FileDialogOutcome::Cancelled});
  } else if (paths.empty()) {
    done({.outcome = plum::FileDialogOutcome::Unavailable, .message = "the browser could not read the file"});
  } else {
    done({.outcome = plum::FileDialogOutcome::Chosen, .paths = std::move(paths)});
  }
}

// clang-format off: it takes the scripts for C++ and breaks them (=== becomes == =)
EM_JS_DEPS(plum_file_dialog, "$FS,$UTF8ToString,$stringToNewUTF8");

// False: the browser would not show it, as no click or key press asks for it.
EM_JS(bool, plum_file_dialog_open, (int number, const char* accept, bool several), {
  if (navigator.userActivation && !navigator.userActivation.isActive) {
    return false;
  }
  const files = Module['plumFiles'];
  const input = document.createElement('input');
  input.type = 'file';
  input.id = 'plum-file-input';
  input.accept = UTF8ToString(accept);
  input.multiple = several;
  input.style.display = 'none';
  document.body.appendChild(input);
  files.dialog = input;
  input.addEventListener('change', async () => {
    const paths = await files.keep(Array.from(input.files).map((file) => ({ file: file, folder: [] })));
    if (files.dialog === input) {
      for (const path of paths) {
        _plum_file_arrived(stringToNewUTF8(path));
      }
      _plum_file_dialog_ended(number, 1);
    }
  });
  input.addEventListener('cancel', () => {
    if (files.dialog === input) {
      _plum_file_dialog_ended(number, 0);
    }
  });
  input.click();
  return true;
});

EM_JS(void, plum_file_dialog_close, (), {
  const files = Module['plumFiles'];
  if (files.dialog) {
    files.dialog.remove();
    files.dialog = null;
  }
});

EM_JS(void, plum_file_download, (const char* file), {
  const path = UTF8ToString(file);
  if (!FS.analyzePath(path).exists) {
    return;  // the program wrote nothing
  }
  const address = URL.createObjectURL(new Blob([FS.readFile(path)], { type: 'application/octet-stream' }));
  FS.unlink(path);
  const link = document.createElement('a');
  link.href = address;
  link.download = path.substring(path.lastIndexOf('/') + 1);
  document.body.appendChild(link);
  link.click();
  link.remove();
  setTimeout(() => { URL.revokeObjectURL(address); }, 60000);
});
// clang-format on

namespace plum::detail {
namespace {

class WebDialog final : public SystemDialog {
 public:
  explicit WebDialog(int number) : number_(number) {}
  ~WebDialog() override {
    waiting().erase(number_);
    plum_file_dialog_close();
  }

 private:
  int number_;
};

class WebDialogs final : public ISystemDialogs {
 public:
  [[nodiscard]] bool supports(FileDialogKind kind) const override { return kind != FileDialogKind::Folder; }

  [[nodiscard]] std::unique_ptr<SystemDialog> open(const DialogRequest& request, Done done) override {
    if (request.kind == FileDialogKind::Save) {
      std::string name = request.options.suggestedName;
      std::ranges::replace(name, '/', '_');
      if (name.empty() || name == "." || name == "..") {
        name = "download";
      }
      done({.outcome = FileDialogOutcome::Chosen, .paths = {newFileFolder() / pathFromText(name)}});
      return nullptr;
    }
    std::string accept;  // the types of all filters: there is one list
    for (const FileFilter& filter : request.options.filters) {
      if (filter.extensions.empty()) {
        accept.clear();
        break;
      }
      for (const std::string& extension : filter.extensions) {
        accept += (accept.empty() ? "" : ",") + std::string{extension.starts_with('.') ? "" : "."} + extension;
      }
    }
    const int number = ++number_;
    waiting()[number] = done;
    prepareFiles();
    if (!plum_file_dialog_open(number, accept.c_str(), request.kind == FileDialogKind::OpenSeveral)) {
      done({.outcome = FileDialogOutcome::Unavailable,
            .message = "a browser opens file dialogs only as the answer to a click or a key press"});
    }
    return std::make_unique<WebDialog>(number);
  }

  void delivered(FileDialogKind kind, const FileDialogResult& result) override {
    if (kind == FileDialogKind::Save && result.chosen()) {
      plum_file_download(pathText(result.paths.front()).c_str());
    }
  }

 private:
  int number_{0};
};

}  // namespace

std::unique_ptr<ISystemDialogs> makeSystemDialogs() { return std::make_unique<WebDialogs>(); }

}  // namespace plum::detail
