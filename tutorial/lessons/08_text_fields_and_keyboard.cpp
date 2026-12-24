// SPDX-License-Identifier: MIT-0
// The code of lesson 8 (see lessons.hpp).
#include <string>

#include "plum/core/state.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"

namespace tutorial {
namespace {

void aField(flecs::entity page) {
  // clang-format off
  // guide:begin a-field
  const plum::State<std::string> name{""};

  const flecs::entity field =
      plum::spawn(page, plum::TextField{.placeholder = "Your name"},
                  plum::LayoutItem{.width = plum::SizeRule::fixed(220)});
  plum::bind(field, &plum::TextField::text, name);

  plum::bindText(plum::makeLabel(page, ""), [name] {
    return name.get().empty() ? std::string{"Who are you?"} : "Hello, " + name.get();
  });
  // guide:end
  // clang-format on
}

void addATask(flecs::entity page) {
  // clang-format off
  // guide:begin add-a-task
  const plum::State<std::string> last{"nothing yet"};

  const flecs::entity row = plum::spawn(
      page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8,
                                  .align = plum::LayoutAlign::Center});
  const flecs::entity field =
      plum::spawn(row, plum::TextField{.placeholder = "What needs to be done?"},
                  plum::LayoutItem{.width = plum::SizeRule::fixed(220)});
  const flecs::entity add =
      plum::makeButton(row, "Add", {.role = plum::ThemeColor::Accent});

  const auto addTask = [field, last] {
    const std::string typed = field.get<plum::TextField>().text;
    if (typed.empty()) {
      return;
    }
    last.set(typed);
    field.ensure<plum::TextField>().text.clear();
    field.modified<plum::TextField>();
  };
  field.observe<plum::TextSubmitted>([addTask] { addTask(); });
  add.observe<plum::Click>([addTask](plum::Click&) { addTask(); });

  plum::bindText(plum::makeLabel(page, ""), [last] { return "Added: " + last.get(); });
  // guide:end
  // clang-format on
}

void escapeClears(flecs::entity page) {
  // clang-format off
  // guide:begin escape-clears
  const flecs::entity field =
      plum::spawn(page, plum::TextField{.text = "Press Escape in here"},
                  plum::LayoutItem{.width = plum::SizeRule::fixed(220)});

  field.observe<plum::KeyInput>([](flecs::entity self, plum::KeyInput& input) {
    if (input.event.key != plum::Key::Escape ||
        input.event.action != plum::KeyAction::Press) {
      return;
    }
    self.ensure<plum::TextField>().text.clear();
    self.modified<plum::TextField>();
    input.handled = true;
  });
  // guide:end
  // clang-format on
}

void focusAgain(flecs::entity page) {
  // clang-format off
  // guide:begin focus-again
  const flecs::entity field =
      plum::spawn(page, plum::TextField{.text = "Something to delete"},
                  plum::LayoutItem{.width = plum::SizeRule::fixed(220)});
  const flecs::entity clear = plum::makeButton(page, "Clear");

  clear.observe<plum::Click>([field](plum::Click&) {
    field.ensure<plum::TextField>().text.clear();
    field.modified<plum::TextField>();
    plum::requestFocus(field.world(), field);
  });
  // guide:end
  // clang-format on
}

void charactersLeft(flecs::entity page) {
  // clang-format off
  // guide:begin characters-left
  const plum::State<std::string> title{""};

  const flecs::entity field =
      plum::spawn(page, plum::TextField{.placeholder = "At most 20 characters",
                                        .maxLength = 20},
                  plum::LayoutItem{.width = plum::SizeRule::fixed(220)});
  plum::bind(field, &plum::TextField::text, title);

  plum::bindText(plum::makeLabel(page, "", 13.0F, plum::ThemeColor::TextDim), [title] {
    return std::to_string(20 - title.get().size()) + " left";
  });
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> textFieldsAndKeyboard() {
  return {
      {"a-field", "A text field, and below it a greeting", aField},
      {"add-a-task", "A text field with an Add button, and a line for the last task added", addATask},
      {"escape-clears", "A text field that Escape empties", escapeClears},
      {"focus-again", "A text field and a button that empties it and goes back to it", focusAgain},
      {"characters-left", "A text field and how many characters still fit", charactersLeft},
  };
}

}  // namespace tutorial
