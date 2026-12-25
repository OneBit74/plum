// SPDX-License-Identifier: MIT-0
// The code of lesson 17 (see lessons.hpp). The app's behavior is in examples/tasks.
#include <string>

#include "plum/core/state.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "app_templates.hpp"
#include "forget_templates.hpp"
#include "lessons.hpp"

namespace tutorial {

namespace app {
namespace {

struct Row : plum::Bundle {
  plum::LayoutContainer layout{.direction = plum::LayoutDirection::Row, .gap = 8, .align = plum::LayoutAlign::Center};
};

}  // namespace

void makeAddBar(const flecs::world& world) {
  // clang-format off
  // guide:begin make-add-bar
  const flecs::entity bar = plum::makeTemplate(world, "AddBar", Row{},
                                               plum::Behaviors{.names = {"add-bar"}});
  plum::spawn(bar, plum::TextField{.placeholder = "What needs to be done?"},
              plum::LayoutItem{.width = plum::SizeRule::grow()}, plum::Part{"field"});
  const flecs::entity add =
      plum::makeButton(bar, "Add", {.role = plum::ThemeColor::Accent});
  add.set<plum::Part>({"add"});
  // guide:end
  // clang-format on
}

}  // namespace app

namespace {

const plum::LayoutContainer kRow{.direction = plum::LayoutDirection::Row, .gap = 10, .align = plum::LayoutAlign::Center};

// clang-format off
// guide:begin stepper-behavior
struct StepperParts {
  plum::PartRef less{"less"};
  plum::PartRef value{"value"};
  plum::PartRef more{"more"};
};

void addStepper(flecs::entity /*stepper*/, const StepperParts& parts) {
  const plum::State<int> count{0};
  plum::bindText(parts.value, [count] { return std::to_string(count.get()); });
  parts.less->observe<plum::Click>([count](plum::Click&) { count.set(count.get() - 1); });
  parts.more->observe<plum::Click>([count](plum::Click&) { count.set(count.get() + 1); });
}
// guide:end
// clang-format on

void steppers(flecs::entity page) {
  forgetTemplates(page.world(), {"Stepper"});
  // clang-format off
  // guide:begin steppers
  plum::behavior<StepperParts>(page.world(), "stepper", addStepper);

  const flecs::entity stepper = plum::makeTemplate(
      page.world(), "Stepper",
      plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 10,
                            .align = plum::LayoutAlign::Center},
      plum::Behaviors{.names = {"stepper"}});
  plum::makeButton(stepper, "-").set<plum::Part>({"less"});
  plum::makeLabel(stepper, "0").set<plum::Part>({"value"});
  plum::makeButton(stepper, "+").set<plum::Part>({"more"});

  plum::instantiate(page, stepper);
  plum::instantiate(page, stepper);
  // guide:end
  // clang-format on
}

// clang-format off
// guide:begin reset-behavior
struct ResetParts {
  plum::PartRef value{"value"};
  plum::PartRef more{"more"};
  plum::PartRef reset{"reset", plum::PartRef::Optional};
};

void addCounter(flecs::entity /*counter*/, const ResetParts& parts) {
  const plum::State<int> count{0};
  plum::bindText(parts.value, [count] { return std::to_string(count.get()); });
  parts.more->observe<plum::Click>([count](plum::Click&) { count.set(count.get() + 1); });
  if (parts.reset) {
    parts.reset->observe<plum::Click>([count](plum::Click&) { count.set(0); });
  }
}
// guide:end
// clang-format on

void optionalPart(flecs::entity page) {
  forgetTemplates(page.world(), {"CounterWithReset", "PlainCounter"});
  plum::behavior<ResetParts>(page.world(), "lesson-counter", addCounter);
  const flecs::entity counter = plum::makeTemplate(page.world(), "PlainCounter", kRow, plum::Behaviors{.names = {"lesson-counter"}});
  plum::makeLabel(counter, "0").set<plum::Part>({"value"});
  plum::makeButton(counter, "+").set<plum::Part>({"more"});
  const flecs::entity withReset = plum::makeVariant(page.world(), "CounterWithReset", counter);
  plum::makeButton(withReset, "Reset").set<plum::Part>({"reset"});
  plum::instantiate(page, counter);
  plum::instantiate(page, withReset);
}

}  // namespace

std::vector<Example> behaviors() {
  return {
      {"steppers", "Two steppers from one template, each with a number between minus and plus", steppers},
      {"optional-part", "Two counters; only the second has a reset button", optionalPart},
  };
}

}  // namespace tutorial
