// SPDX-License-Identifier: MIT-0
// The code of lesson 21 (see lessons.hpp). What it adds to the app is in examples/tasks.
#include <string>
#include <vector>

#include "plum/core/state.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"
#include "tasks_app.hpp"

namespace tutorial {
namespace {

// The app, and what a screen reader is told about it.
void readAloud(flecs::entity page) {
  const flecs::entity app = runTasksApp(page, {"Water the plants", "Call Ada"});
  const plum::State<std::string> told{""};
  plum::makeButton(page, "What does a screen reader get?").observe<plum::Click>([app, told](plum::Click&) {
    plum::afterEvents(app.world(), [app, told] {
      std::string lines;
      for (const plum::AccessNode& node : plum::buildAccessTree(app, 1.0F, {}, nullptr, false)) {
        if (node.role != plum::AccessRole::Window && node.role != plum::AccessRole::ScrollView) {
          lines += (lines.empty() ? "" : "\n") + plum::describeAccessNode(node);
        }
      }
      told.set(lines);
    });
  });
  const flecs::entity text = plum::makeLabel(page, "", 14, plum::ThemeColor::TextDim);
  plum::bindText(text, [told] { return told.get(); });
}

void ownButton(flecs::entity page) {
  // clang-format off
  // guide:begin own-button
  const flecs::entity swatch = plum::spawn(
      page, plum::LayoutItem{plum::SizeRule::fixed(40), plum::SizeRule::fixed(40)},
      plum::surface(plum::ThemeColor::Danger, plum::ThemeRadius::Round),
      plum::Interactive{}, plum::Focusable{}, plum::Accessible{.name = "Red"});

  const plum::State<int> chosen{0};
  swatch.observe<plum::Click>([chosen](plum::Click&) { chosen.set(chosen.get() + 1); });
  plum::bindText(plum::makeLabel(page, ""), [chosen] {
    return "Chosen " + std::to_string(chosen.get()) + " times";
  });
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> forEveryone() {
  return {
      {"read-aloud", "The to-do app, and a button that lists what a screen reader is told", readAloud},
      {"own-button", "A red dot that can be pressed, and how often it was", ownButton},
  };
}

}  // namespace tutorial
