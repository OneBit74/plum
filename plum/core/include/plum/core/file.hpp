// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cerrno>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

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

namespace detail {

/// All bytes of a file, into a std::string or a vector of bytes. An error in the middle of reading
/// is one too: what came before it is not the file. With C stdio, as libc++'s ifstream traps in
/// WebAssembly builds when it is made inside exception handling.
template <typename Bytes = std::string>
[[nodiscard]] std::expected<Bytes, std::error_code> readFile(const std::filesystem::path& path) {
  const auto failed = [] { return std::unexpected{std::error_code{errno != 0 ? errno : EIO, std::generic_category()}}; };
  errno = 0;
  const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file{openFile(path, "rb"), &std::fclose};
  if (file == nullptr) {
    return failed();
  }
  Bytes bytes;
  typename Bytes::value_type chunk[16384];
  static_assert(sizeof(chunk[0]) == 1);
  while (const std::size_t count = std::fread(chunk, 1, sizeof(chunk), file.get())) {
    bytes.insert(bytes.end(), chunk, chunk + count);
  }
  if (std::ferror(file.get()) != 0) {
    return failed();
  }
  return bytes;
}

}  // namespace detail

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
