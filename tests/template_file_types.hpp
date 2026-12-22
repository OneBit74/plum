// SPDX-License-Identifier: MPL-2.0
#pragma once

// What template_files/*.plum name besides the engine's components.

#include <string>

namespace template_file_test {
// An application's component, outside plum::.
struct Health {
  int points{100};
  std::string name{};
};
}  // namespace template_file_test
