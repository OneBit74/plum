// SPDX-License-Identifier: MIT-0
#pragma once

// examples/tasks, the app of part two, running in a lesson. Its namespace is `todo`, as in
// examples/todo, which the lessons of part one run; so the tutorial compiles it under another name
// (CMakeLists.txt).

#include <string>
#include <vector>

#include <flecs.h>

namespace tutorial {

/// Puts the app with these tasks into `parent`, as wide and high as a small window. It keeps its
/// tasks and what can be undone as long as it is there.
flecs::entity runTasksApp(flecs::entity parent, const std::vector<std::string>& titles);

}  // namespace tutorial
