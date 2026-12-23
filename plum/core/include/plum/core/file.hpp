// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>

namespace plum {

/// Opens a file with C stdio (`mode` as for std::fopen, ASCII). On Windows, where narrow file
/// names use the system's code page, it opens the wide name, so any path works.
[[nodiscard]] inline std::FILE* openFile(const std::filesystem::path& path, const char* mode) {
#if defined(_WIN32)
  std::wstring wide;
  for (const char* c = mode; *c != '\0'; ++c) {
    wide += static_cast<wchar_t>(*c);
  }
  return _wfopen(path.c_str(), wide.c_str());
#else
  return std::fopen(path.c_str(), mode);
#endif
}

/// The path as UTF-8 text, for messages and keys. (On Windows path::string() converts to the
/// system's code page and throws for characters it lacks.)
[[nodiscard]] inline std::string pathText(const std::filesystem::path& path) {
  const std::u8string text = path.u8string();
  return {text.begin(), text.end()};
}

/// The path that UTF-8 text names: the opposite of pathText().
[[nodiscard]] inline std::filesystem::path pathFromText(std::string_view text) {
#if defined(_WIN32)
  return std::filesystem::path{std::u8string{text.begin(), text.end()}};
#else
  return std::filesystem::path{text};  // names are bytes here, in whatever encoding
#endif
}

}  // namespace plum
