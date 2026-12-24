// SPDX-License-Identifier: MPL-2.0
// Opening an address in the user's browser, per system. No shell sees it anywhere.
#include "open_url.hpp"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#elif defined(__APPLE__)
#include "objc.hpp"
#elif defined(_WIN32)
#include <windows.h>

#include <shellapi.h>

#include <cstdint>
#else
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <thread>

extern char** environ;  // NOLINT(readability-redundant-declaration): not declared everywhere
#endif

#if defined(__EMSCRIPTEN__)
// clang-format off: it takes the script for C++
// `noopener`: the page that opens gets no hold of this one; open() then always returns null.
EM_JS(void, plum_open_url, (const char* url), {
  window.open(UTF8ToString(url), '_blank', 'noopener');
});
// clang-format on
#endif

namespace plum::detail {

#if defined(__EMSCRIPTEN__)

bool openWithSystem(const std::string& url) {
  plum_open_url(url.c_str());
  return true;
}

#elif defined(__APPLE__)

bool openWithSystem(const std::string& url) {
  const AutoreleasePool pool;
  const id text = nsString(url);
  const id address = text != nullptr ? send<id>(type("NSURL"), "URLWithString:", text) : nullptr;
  return address != nullptr &&
         send<signed char>(send<id>(type("NSWorkspace"), "sharedWorkspace"), "openURL:", address) != kNo;
}

#elif defined(_WIN32)

bool openWithSystem(const std::string& url) {
  const std::wstring wide{url.begin(), url.end()};  // ASCII only
  const HINSTANCE result = ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  return reinterpret_cast<std::intptr_t>(result) > 32;  // as documented: up to 32 are errors
}

#else

bool openWithSystem(const std::string& url) {
  std::string program = "xdg-open";
  std::string address = url;
  const std::array<char*, 3> arguments{program.data(), address.data(), nullptr};
  posix_spawn_file_actions_t files{};
  posix_spawn_file_actions_init(&files);
  for (const int stream : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO}) {
    posix_spawn_file_actions_addopen(&files, stream, "/dev/null", O_RDWR, 0);
  }
  pid_t child = -1;
  const int failed = posix_spawnp(&child, program.c_str(), &files, nullptr, arguments.data(), environ);
  posix_spawn_file_actions_destroy(&files);
  if (failed != 0) {
    return false;
  }
  // It may run as long as the browser does; someone has to collect it when it ends.
  std::thread{[child] {
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
  }}.detach();
  return true;
}

#endif

}  // namespace plum::detail
