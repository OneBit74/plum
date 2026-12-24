// SPDX-License-Identifier: MIT-0
// The code of lesson 7 (see lessons.hpp).
#include <string>

#include "plum/core/state.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"

namespace tutorial {
namespace {

void doneState(flecs::entity page) {
  // clang-format off
  // guide:begin done-state
  const plum::State<bool> done{false};

  const flecs::entity box = plum::spawn(page, plum::Checkbox{.label = "Water the plants"});
  plum::bind(box, &plum::Checkbox::checked, done);

  const flecs::entity toggle =
      plum::spawn(page, plum::ToggleSwitch{.label = "The same task"});
  plum::bind(toggle, &plum::ToggleSwitch::on, done);

  const flecs::entity label = plum::makeLabel(page, "");
  plum::bindText(label, [done] { return done.get() ? "Done" : "Still to do"; });
  // guide:end
  // clang-format on
}

void tasksLeft(flecs::entity page) {
  // clang-format off
  // guide:begin tasks-left
  const plum::State<bool> plants{false};
  const plum::State<bool> rent{true};

  plum::bind(plum::spawn(page, plum::Checkbox{.label = "Water the plants"}),
             &plum::Checkbox::checked, plants);
  plum::bind(plum::spawn(page, plum::Checkbox{.label = "Pay the rent"}),
             &plum::Checkbox::checked, rent);

  const flecs::entity left = plum::makeLabel(page, "", 0, plum::ThemeColor::TextDim);
  plum::bindText(left, [plants, rent] {
    const int count = (plants.get() ? 0 : 1) + (rent.get() ? 0 : 1);
    return count == 0 ? std::string{"Nothing to do"} : std::to_string(count) + " left";
  });

  const flecs::entity again = plum::makeButton(page, "Start again");
  plum::bindShown(again, [plants, rent] { return plants.get() || rent.get(); });
  again.observe<plum::Click>([plants, rent](plum::Click&) {
    plants.set(false);
    rent.set(false);
  });
  // guide:end
  // clang-format on
}

void resetCounter(flecs::entity page) {
  // clang-format off
  // guide:begin reset-counter
  const plum::State<int> count{0};

  plum::bindText(plum::makeLabel(page, ""), [count] {
    return "Clicked " + std::to_string(count.get()) + " times";
  });
  plum::makeButton(page, "Click me").observe<plum::Click>([count](plum::Click&) {
    count.set(count.get() + 1);
  });

  const flecs::entity reset = plum::makeButton(page, "Reset");
  reset.observe<plum::Click>([count](plum::Click&) { count.set(0); });
  plum::bindShown(reset, [count] { return count.get() > 0; });
  // guide:end
  // clang-format on
}

void sliderText(flecs::entity page) {
  // clang-format off
  // guide:begin slider-text
  const plum::State<float> volume{50.0F};

  const flecs::entity slider =
      plum::spawn(page, plum::Slider{.min = 0, .max = 100},
                  plum::LayoutItem{plum::SizeRule::fixed(200), plum::SizeRule::fixed(6)});
  plum::bind(slider, &plum::Slider::value, volume);

  plum::bindText(plum::makeLabel(page, ""), [volume] {
    return "Volume: " + std::to_string(static_cast<int>(volume.get())) + " %";
  });
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> stateAndBindings() {
  return {
      {"done-state", "A checkbox, a switch and a text that say the same", doneState},
      {"tasks-left", "Two tasks, a line that says how many are left, and a button that appears when one is done", tasksLeft},
      {"reset-counter", "A counter with a button to count; the reset button appears after the first click", resetCounter},
      {"slider-text", "A slider and a text with its value", sliderText},
  };
}

}  // namespace tutorial
