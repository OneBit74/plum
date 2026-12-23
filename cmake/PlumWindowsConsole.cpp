// SPDX-License-Identifier: MPL-2.0
// Compiled into Windows programs without a console window (plum_program, PlumApp.cmake).
// Windows gives such a program no stdout and stderr when a terminal starts it; this connects
// them to that terminal. Output that is redirected to a file or a pipe stays as it is, and a
// program started from Explorer has no terminal and prints nowhere.
#if defined(_WIN32)
#include <cstdio>
#include <io.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {

struct Output {
  std::FILE* file;
  DWORD which;
  HANDLE handle{nullptr};
  bool connected{false};

  // Where the program was told to print: a file, a pipe, or a console that is there already.
  void look() {
    handle = GetStdHandle(which);
    connected = handle != nullptr && handle != INVALID_HANDLE_VALUE && GetFileType(handle) != FILE_TYPE_UNKNOWN &&
                _fileno(file) >= 0;
  }
};

struct ParentConsole {
  ParentConsole() {
    Output outputs[]{{.file = stdout, .which = STD_OUTPUT_HANDLE}, {.file = stderr, .which = STD_ERROR_HANDLE}};
    bool all = true;
    for (Output& output : outputs) {
      output.look();
      all = all && output.connected;
    }
    if (all || AttachConsole(ATTACH_PARENT_PROCESS) == 0) {
      return;
    }
    for (const Output& output : outputs) {
      if (output.connected) {
        SetStdHandle(output.which, output.handle);  // attaching may have replaced it
      } else if (std::freopen("CONOUT$", "w", output.file) != nullptr) {
        std::setvbuf(output.file, nullptr, _IONBF, 0);
      }
    }
  }
};

// Before the program's own globals, which may print.
[[gnu::init_priority(101)]] const ParentConsole parentConsole;

}  // namespace
#endif
