// SPDX-License-Identifier: MIT-0
#pragma once

// Pictures of running examples, for texts shown where they cannot run: the guide (guide_images)
// and the tutorial's lessons on GitHub (tutorial_images). Needs a GPU, like the sandbox.

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "guide_examples.hpp"

namespace plum::guide {

/// Renders each example in a hidden window to `directory`/<name>.png, cropped to what it drew.
/// Returns the logical widths by name, 0 for those that failed. The pictures are in physical
/// pixels (2x on a Retina screen); show them at their logical size.
[[nodiscard]] std::map<std::string, int> renderExamples(const std::vector<Example>& examples, const std::filesystem::path& directory);

[[nodiscard]] std::string readFile(const std::filesystem::path& path);

}  // namespace plum::guide
