// SPDX-License-Identifier: MPL-2.0
// A Windows program made with plum_program, without a console. Prints what its manifest and
// icon came to; windows_program_test.cpp starts it and reads that.
#if defined(_WIN32)
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00  // Windows 10, for the functions that tell the DPI awareness
#include <cstdio>
#include <filesystem>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

int main() {
  std::printf("code page %u\n", GetACP());

  // The narrow file functions take UTF-8 with it.
  const std::filesystem::path directory = std::filesystem::temp_directory_path();
  const std::filesystem::path file = directory / L"plum \u65E5\u672C \u00FC.txt";
  const auto utf8 = file.u8string();
  const std::string narrow{utf8.begin(), utf8.end()};
  std::FILE* written = std::fopen(narrow.c_str(), "wb");
  if (written != nullptr) {
    std::fclose(written);
  }
  std::printf("file %s\n", written != nullptr && std::filesystem::exists(file) ? "opened" : "missing");
  std::error_code error;
  std::filesystem::remove(file, error);

  const bool sharp = AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),
                                                  DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != FALSE;
  std::printf("dpi %s\n", sharp ? "per monitor v2" : "other");

  // As GLFW loads it (LoadImageW), at the sizes in the program.
  for (const int size : {16, 32, 48, 256}) {
    auto* icon = static_cast<HICON>(
        LoadImageW(GetModuleHandleW(nullptr), L"GLFW_ICON", IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
    ICONINFO info{};
    BITMAP bitmap{};
    if (icon != nullptr && GetIconInfo(icon, &info) != FALSE) {
      GetObjectW(info.hbmColor, sizeof bitmap, &bitmap);
    }
    std::printf("icon %d: %ld\n", size, bitmap.bmWidth);
  }
  std::fprintf(stderr, "an error\n");
  return 0;
}
#endif
