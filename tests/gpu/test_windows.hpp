// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdlib>

namespace plum::testing_support {

/// Whether the GPU tests show their windows: hidden, so that they are in nobody's way, but on
/// Wayland (tools/wayland-test.sh), where a hidden window cannot be drawn into.
[[nodiscard]] inline bool testWindowsShown() { return std::getenv("PLUM_TEST_SHOW_WINDOWS") != nullptr; }

}  // namespace plum::testing_support
