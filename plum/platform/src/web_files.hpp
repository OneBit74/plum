// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <filesystem>
#include <functional>
#include <vector>

#include "plum/platform/window.hpp"

namespace plum::detail {

/// Calls `dropped` with the files dropped on the page's canvas (positions in window
/// coordinates) once they are copied into the page's file system. `window` names the
/// listener. Instead of GLFW's drop callback: Emscripten's copies every drop into one folder,
/// where a file replaces an earlier one of the same name, does not say where on the canvas
/// it was, and never reports a drop with a folder that is empty or a file it cannot read.
void listenForDroppedFiles(const void* window, std::function<void(FileDrop)> dropped);
void stopListeningForDroppedFiles(const void* window);

/// The page's side of it (Module.plumFiles); the functions here call it themselves.
void prepareFiles();
/// A new, empty folder in the page's file system.
[[nodiscard]] std::filesystem::path newFileFolder();
/// The files that the page reported (plum_file_arrived()) since the last call.
[[nodiscard]] std::vector<std::filesystem::path> takeArrivedFiles();

}  // namespace plum::detail
