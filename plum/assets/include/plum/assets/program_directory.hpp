// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <filesystem>

namespace plum {

/// The directory the running program's file is in; empty when it cannot be found out (and in
/// a browser). For assets shipped next to the program:
///
///     AssetConfig{.root = programDirectory() / "assets"}
///
/// `programDirectory() / path` is `path` itself when that is absolute, so one expression
/// serves a build with an absolute assets directory compiled in, too.
[[nodiscard]] std::filesystem::path programDirectory();

}  // namespace plum
