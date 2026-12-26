// SPDX-License-Identifier: MIT-0
// The code of lesson 19 (see lessons.hpp). The files it shows are in first_templates, and with the
// new look in examples/tasks/templates.
#include <cstdio>
#include <string>
#include <string_view>

#include "plum/core/state.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "forget_templates.hpp"
#include "lessons.hpp"
#include "tasks_app.hpp"

namespace tutorial {
namespace {

constexpr const char* kBadge = R"(// PLUM template 1
node("Badge",
  LayoutContainer{.padding = {14, 8, 14, 8}, .gap = 4},
  BoxVisual{},
  Themed{.box = ThemeColor::Accent,
         .radius = ThemeRadius::Control},
  node("title",
    TextVisual{.text = "Change me", .size = 18},
    Themed{.text = ThemeColor::TextOnAccent})))";

// A template file to edit, and two instances that follow it: what watchTemplates() does with files.
void liveTemplate(flecs::entity page) {
  forgetTemplates(page.world(), {"Badge"});
  const flecs::entity editor = plum::spawn(
      page, plum::TextField{.text = kBadge, .fontPath = "fonts/JetBrainsMonoNL-Regular.ttf", .textSize = 13, .multiline = true, .padding = {12, 10}},
      plum::LayoutItem{.width = plum::SizeRule::grow(), .height = plum::SizeRule::fixed(250), .minSize = {320, 0}}, plum::Accessible{.name = "Template file"});
  plum::afterEvents(page.world(), [editor] {  // shown from its first line, not from the caret at its end
    if (editor.is_alive() && editor.has<plum::TextFieldState>()) {
      auto& state = editor.ensure<plum::TextFieldState>();
      state.editor.moveTo(0, false);
      state.revealCaret = true;
    }
  });
  const plum::State<std::string> problem{""};
  const flecs::entity message = plum::makeLabel(page, "", 13, plum::ThemeColor::Danger);
  plum::bindText(message, [problem] { return problem.get(); });
  const flecs::entity shown = plum::spawn(page, plum::rowLayout(12));
  const auto badge = plum::readTemplate(page.world(), kBadge);
  if (!badge) {
    problem.set(badge.error().message);
    return;
  }
  plum::instantiate(shown, *badge);
  plum::instantiate(shown, *badge);
  editor.observe<plum::TextChanged>([badge = *badge, problem, editor] {
    plum::afterEvents(editor.world(), [badge, problem, text = editor.get<plum::TextField>().text] {
      const auto updated = plum::updateTemplate(badge, text);
      problem.set(updated ? std::string{} : "Line " + std::to_string(updated.error().line) + ": " + updated.error().message);
    });
  });
}

constexpr char kFirstRow[] = {
#embed "first_templates/first_task_row.plum"
};
constexpr char kFirstBar[] = {
#embed "first_templates/first_add_bar.plum"
};
constexpr char kNewRow[] = {
#embed "../../examples/tasks/templates/task_row.plum"
};
constexpr char kNewBar[] = {
#embed "../../examples/tasks/templates/add_bar.plum"
};

// The app, and a switch between its first template files and the new ones.
void newLook(flecs::entity page) {
  const flecs::entity look = plum::spawn(page, plum::ToggleSwitch{.on = true, .label = "The new files"});
  runTasksApp(page, {"Learn PLUM", "Water the plants", "Call Ada"}, 1);
  look.observe<plum::Toggled>([look](plum::Toggled& toggled) {
    plum::afterEvents(look.world(), [look, on = toggled.on] {
      if (!look.is_alive()) {
        return;  // the reader went to another lesson
      }
      const flecs::world world = look.world();
      const auto change = [&](const char* name, std::string_view text) {
        if (const flecs::entity made = plum::findTemplate(world, name); made.is_valid()) {
          if (const auto updated = plum::updateTemplate(made, text); !updated) {
            std::fprintf(stderr, "%s, line %d: %s\n", name, updated.error().line, updated.error().message.c_str());
          }
        }
      };
      change("TaskRow", on ? std::string_view{kNewRow, sizeof(kNewRow)} : std::string_view{kFirstRow, sizeof(kFirstRow)});
      change("AddBar", on ? std::string_view{kNewBar, sizeof(kNewBar)} : std::string_view{kFirstBar, sizeof(kFirstBar)});
    });
  });
}

}  // namespace

std::vector<Example> templateFiles() {
  return {
      {"live-template", "A template file in a text field, and below it two instances of it", liveTemplate},
      {"new-look", "The to-do app with a card for every task, and a switch back to the first files", newLook},
  };
}

}  // namespace tutorial
