// SPDX-License-Identifier: MPL-2.0
#include "plum/assets/library_assets.hpp"

#include <system_error>
#include <utility>
#include <vector>

#include "plum/assets/image_cache.hpp"

namespace plum {
namespace {

std::vector<LibraryAssets>& all() {
  static std::vector<LibraryAssets> libraries;  // filled before main(): no order with others
  return libraries;
}

bool isThere(const std::filesystem::path& file) {
  std::error_code error;
  return std::filesystem::exists(file, error) || std::filesystem::exists(doubleScaleFile(file), error);
}

}  // namespace

std::span<const LibraryAssets> libraryAssets() { return all(); }

bool detail::addLibraryAssets(std::string name, std::filesystem::path directory) {
  all().push_back({.name = std::move(name), .directory = std::move(directory)});
  return true;
}

std::filesystem::path detail::assetFile(const std::filesystem::path& root, const std::filesystem::path& path) {
  if (path.is_absolute()) {
    return path.lexically_normal();
  }
  std::filesystem::path own = (root / path).lexically_normal();
  if (all().empty() || isThere(own)) {
    return own;
  }
  const std::filesystem::path inside = path.lexically_normal();
  for (const LibraryAssets& library : all()) {
    if (!inside.empty() && *inside.begin() == std::filesystem::path{library.name}) {
      return (library.directory / inside.lexically_relative(library.name)).lexically_normal();
    }
  }
  return own;
}

}  // namespace plum
