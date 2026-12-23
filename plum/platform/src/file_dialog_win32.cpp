// SPDX-License-Identifier: MPL-2.0
// Windows: the system's item dialogs. Show() returns only at the end, so each dialog has a
// thread of its own and the program's frames go on. The system disables the owner meanwhile.
#include "file_dialogs.hpp"

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>

#include "plum/core/file.hpp"

namespace plum::detail {
namespace {

std::wstring wide(const std::string& utf8) {
  const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  std::wstring text(static_cast<std::size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), text.data(), length);
  return text;
}

template <typename T>
struct Release {
  void operator()(T* object) const { object->Release(); }
};
template <typename T>
using ComPtr = std::unique_ptr<T, Release<T>>;

template <typename T>
ComPtr<T> created(REFCLSID type) {
  void* object = nullptr;
  return ComPtr<T>{SUCCEEDED(CoCreateInstance(type, nullptr, CLSCTX_INPROC_SERVER, __uuidof(T), &object))
                       ? static_cast<T*>(object)
                       : nullptr};
}

// Shared by the program's thread and the dialog's.
struct Shared {
  DialogRequest request;
  ISystemDialogs::Done done;
  std::atomic<bool> closing{false};
  std::atomic<HWND> listener{nullptr};  // a message window of the dialog's thread
  HANDLE ended{CreateEventW(nullptr, TRUE, FALSE, nullptr)};

  Shared(DialogRequest asked, ISystemDialogs::Done report) : request(std::move(asked)), done(std::move(report)) {}
  Shared(const Shared&) = delete;
  Shared& operator=(const Shared&) = delete;
  ~Shared() { CloseHandle(ended); }
};

constexpr UINT kClose = WM_APP + 1;

// Closes the dialog `GWLP_USERDATA` points to, on its own thread. A dialog that is not
// showing yet refuses: tried again shortly after.
LRESULT CALLBACK listen(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  if (message != kClose && message != WM_TIMER) {
    return DefWindowProcW(window, message, wParam, lParam);
  }
  auto* dialog = reinterpret_cast<IFileDialog*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (dialog != nullptr) {
    constexpr UINT kAgain = 30;  // ms
    dialog->Close(HRESULT_FROM_WIN32(ERROR_CANCELLED));
    SetTimer(window, 1, kAgain, nullptr);  // until Show() returned and the window is gone
  }
  return 0;
}

std::filesystem::path pathOf(IShellItem& item) {
  PWSTR name = nullptr;
  if (FAILED(item.GetDisplayName(SIGDN_FILESYSPATH, &name))) {
    return {};
  }
  std::filesystem::path path{name};
  CoTaskMemFree(name);
  return path;
}

void prepare(IFileDialog& dialog, const DialogRequest& request) {
  const FileDialogOptions& options = request.options;
  FILEOPENDIALOGOPTIONS flags{};
  dialog.GetOptions(&flags);
  flags |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR;
  if (request.kind == FileDialogKind::OpenSeveral) {
    flags |= FOS_ALLOWMULTISELECT;
  } else if (request.kind == FileDialogKind::Folder) {
    flags |= FOS_PICKFOLDERS;
  }
  dialog.SetOptions(flags);
  if (!options.title.empty()) {
    dialog.SetTitle(wide(options.title).c_str());
  }
  if (request.kind != FileDialogKind::Folder && !options.filters.empty()) {
    std::vector<std::pair<std::wstring, std::wstring>> texts;
    for (const FileFilter& filter : options.filters) {
      std::string patterns;
      for (const std::string& extension : filter.extensions) {
        patterns += (patterns.empty() ? "*." : ";*.") + extension.substr(extension.starts_with('.') ? 1 : 0);
      }
      texts.emplace_back(wide(filter.name), patterns.empty() ? L"*.*" : wide(patterns));
    }
    std::vector<COMDLG_FILTERSPEC> types;
    for (const auto& [name, patterns] : texts) {
      types.push_back({.pszName = name.c_str(), .pszSpec = patterns.c_str()});
    }
    dialog.SetFileTypes(static_cast<UINT>(types.size()), types.data());
    if (const std::vector<std::string>& first = options.filters.front().extensions; !first.empty()) {
      // Added to a name typed without one; follows the filter the user chooses.
      dialog.SetDefaultExtension(wide(first.front().substr(first.front().starts_with('.') ? 1 : 0)).c_str());
    }
  }
  if (!options.folder.empty()) {
    void* folder = nullptr;
    std::filesystem::path native = options.folder;
    if (SUCCEEDED(SHCreateItemFromParsingName(native.make_preferred().c_str(), nullptr, __uuidof(IShellItem), &folder))) {
      const ComPtr<IShellItem> item{static_cast<IShellItem*>(folder)};
      dialog.SetFolder(item.get());
    }
  }
  if (request.kind == FileDialogKind::Save && !options.suggestedName.empty()) {
    dialog.SetFileName(wide(options.suggestedName).c_str());
  }
}

FileDialogResult resultOf(IFileDialog& dialog, FileDialogKind kind) {
  FileDialogResult result{.outcome = FileDialogOutcome::Chosen};
  const auto add = [&result](IShellItem* chosen) {
    if (const ComPtr<IShellItem> item{chosen}; item != nullptr) {
      if (std::filesystem::path path = pathOf(*item); !path.empty()) {
        result.paths.push_back(std::move(path));
      }
    }
  };
  if (kind == FileDialogKind::OpenSeveral) {
    IShellItemArray* found = nullptr;
    // An IFileOpenDialog for every kind but Save (see show()).
    if (SUCCEEDED(static_cast<IFileOpenDialog&>(dialog).GetResults(&found))) {
      const ComPtr<IShellItemArray> items{found};
      DWORD count = 0;
      items->GetCount(&count);
      for (DWORD i = 0; i < count; ++i) {
        IShellItem* item = nullptr;
        items->GetItemAt(i, &item);
        add(item);
      }
    }
  } else {
    IShellItem* item = nullptr;
    dialog.GetResult(&item);
    add(item);
  }
  if (result.paths.empty()) {
    result = {.outcome = FileDialogOutcome::Unavailable, .message = "what was chosen is not a file"};
  }
  return result;
}

FileDialogResult show(Shared& shared) {
  const FileDialogKind kind = shared.request.kind;
  ComPtr<IFileDialog> dialog;
  if (kind == FileDialogKind::Save) {
    dialog.reset(created<IFileSaveDialog>(CLSID_FileSaveDialog).release());
  } else {
    dialog.reset(created<IFileOpenDialog>(CLSID_FileOpenDialog).release());
  }
  if (dialog == nullptr) {
    return {.outcome = FileDialogOutcome::Unavailable, .message = "Windows cannot make its file dialog"};
  }
  prepare(*dialog, shared.request);
  const HWND listener = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
  SetWindowLongPtrW(listener, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(dialog.get()));
  SetWindowLongPtrW(listener, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&listen));
  shared.listener.store(listener);
  HRESULT shown = HRESULT_FROM_WIN32(ERROR_CANCELLED);
  if (!shared.closing.load()) {  // from here on the listener gets it
    shown = dialog->Show(static_cast<HWND>(shared.request.owner.window));
  }
  shared.listener.store(nullptr);
  DestroyWindow(listener);
  if (SUCCEEDED(shown)) {
    return resultOf(*dialog, kind);
  }
  if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
    return {.outcome = FileDialogOutcome::Cancelled};
  }
  return {.outcome = FileDialogOutcome::Unavailable, .message = "Windows cannot show its file dialog"};
}

class Win32Dialog final : public SystemDialog {
 public:
  Win32Dialog(const DialogRequest& request, ISystemDialogs::Done done)
      : shared_(std::make_shared<Shared>(request, std::move(done))) {
    std::thread([shared = shared_] {
      const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
      const FileDialogResult result = show(*shared);
      if (SUCCEEDED(initialized)) {
        CoUninitialize();
      }
      if (!shared->closing.load()) {
        shared->done(result);
      }
      SetEvent(shared->ended);
    }).detach();
  }
  // Waits until the dialog is gone: its owner may be destroyed next. The two windows'
  // threads send each other messages meanwhile, which have to be taken here.
  ~Win32Dialog() override {
    shared_->closing.store(true);
    if (const HWND listener = shared_->listener.load(); listener != nullptr) {
      PostMessageW(listener, kClose, 0, 0);
    }
    const ULONGLONG end = GetTickCount64() + 3000;  // a dialog that hangs is left behind
    for (ULONGLONG now = GetTickCount64(); now < end; now = GetTickCount64()) {
      if (MsgWaitForMultipleObjects(1, &shared_->ended, FALSE, static_cast<DWORD>(end - now), QS_SENDMESSAGE) !=
          WAIT_OBJECT_0 + 1) {
        break;
      }
      MSG message{};
      PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | (QS_SENDMESSAGE << 16U));
    }
  }

 private:
  std::shared_ptr<Shared> shared_;
};

class Win32Dialogs final : public ISystemDialogs {
 public:
  [[nodiscard]] bool supports(FileDialogKind /*kind*/) const override { return true; }
  [[nodiscard]] std::unique_ptr<SystemDialog> open(const DialogRequest& request, Done done) override {
    return std::make_unique<Win32Dialog>(request, std::move(done));
  }
};

}  // namespace

std::unique_ptr<ISystemDialogs> makeSystemDialogs() { return std::make_unique<Win32Dialogs>(); }

}  // namespace plum::detail
