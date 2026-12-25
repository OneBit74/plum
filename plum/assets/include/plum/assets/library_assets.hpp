// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <filesystem>
#include <span>
#include <string>

namespace plum {

/// The assets of a library the program links (CMake function plum_widget_library()): files
/// below `name`/ are in `directory`, unless the program has one of that path itself.
struct LibraryAssets {
  std::string name;
  std::filesystem::path directory;
};

/// Those of this program that are read where the library has them, as in development builds on
/// macOS and Linux. Empty where they are among the program's own files: on Windows, on the web,
/// in portable Linux programs and installed ones.
[[nodiscard]] std::span<const LibraryAssets> libraryAssets();

namespace detail {
/// For the code that plum_add_assets() generates, before main().
bool addLibraryAssets(std::string name, std::filesystem::path directory);
/// The file `path` stands for with the program's assets in `root`.
[[nodiscard]] std::filesystem::path assetFile(const std::filesystem::path& root, const std::filesystem::path& path);
}  // namespace detail

}  // namespace plum
