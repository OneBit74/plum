// SPDX-License-Identifier: MIT-0
// The code of lesson 19 (see lessons.hpp). The files it shows are in examples/tasks/templates.
#include <string>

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
  const flecs::entity shown = plum::spawn(page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 12, .align = plum::LayoutAlign::Center});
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

}  // namespace

std::vector<Example> templateFiles() {
  return {{"live-template", "A template file in a text field, and below it two instances of it", liveTemplate}};
}

}  // namespace tutorial
