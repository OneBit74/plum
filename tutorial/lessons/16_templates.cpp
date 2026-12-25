// SPDX-License-Identifier: MIT-0
// The code of lesson 16 (see lessons.hpp). The app's templates are files from lesson 18 on
// (examples/tasks/templates); tests/tutorial_test.cpp checks that they are the same as here.
#include "plum/core/state.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "app_templates.hpp"
#include "forget_templates.hpp"
#include "lessons.hpp"

namespace tutorial {

namespace app {
namespace {

// As in the app since lesson 15.
struct Row : plum::Bundle {
  plum::LayoutContainer layout{.direction = plum::LayoutDirection::Row, .gap = 8, .align = plum::LayoutAlign::Center};
};

}  // namespace

// clang-format off
// guide:begin make-templates
void makeTemplates(const flecs::world& world) {
  const flecs::entity row = plum::makeTemplate(world, "TaskRow", Row{});
  plum::spawn(row, plum::Checkbox{}, plum::Part{"box"});
  const flecs::entity remove =
      plum::makeButton(row, "Remove", {.textSize = 13, .padding = {8, 3, 8, 3}});
  plum::compose(remove, plum::LayoutItem{.shrink = 0, .pushToEnd = true},
                plum::Part{"remove"});
}
// guide:end
// clang-format on

}  // namespace app

namespace {

void tags(flecs::entity page) {
  forgetTemplates(page.world(), {"Tag"});
  // clang-format off
  // guide:begin a-template
  const flecs::entity tag = plum::makeTemplate(
      page.world(), "Tag", plum::LayoutContainer{.padding = {12, 5, 12, 5}},
      plum::surface(plum::ThemeColor::Raised, plum::ThemeRadius::Round));
  plum::makeLabel(tag, "Tag").set<plum::Part>({"name"});

  for (const char* text : {"home", "work", "garden"}) {
    const flecs::entity made = plum::instantiate(page, tag);
    const flecs::entity name = plum::part(made, "name");
    name.ensure<plum::TextVisual>().text = text;
    name.modified<plum::TextVisual>();
  }

  const flecs::entity paint = plum::makeButton(page, "Paint the template");
  paint.observe<plum::Click>([tag](plum::Click&) {
    tag.ensure<plum::Themed>().box = plum::ThemeColor::Accent;
    plum::templateChanged(tag);
  });
  // guide:end
  // clang-format on
}

void variant(flecs::entity page) {
  forgetTemplates(page.world(), {"UrgentLabel", "PlainLabel"});
  // clang-format off
  // guide:begin a-variant
  const flecs::entity plain = plum::makeTemplate(
      page.world(), "PlainLabel", plum::LayoutContainer{.padding = {12, 5, 12, 5}},
      plum::surface(plum::ThemeColor::Raised, plum::ThemeRadius::Round));
  plum::makeLabel(plain, "Call Ada").set<plum::Part>({"name"});

  const flecs::entity urgent = plum::makeVariant(page.world(), "UrgentLabel", plain);
  urgent.ensure<plum::Themed>().box = plum::ThemeColor::Danger;

  plum::instantiate(page, plain);
  plum::instantiate(page, urgent);

  const flecs::entity change = plum::makeButton(page, "Make the corners square");
  change.observe<plum::Click>([plain](plum::Click&) {
    plain.ensure<plum::Themed>().radius = plum::ThemeRadius::Control;
    plum::templateChanged(plain);
  });
  // guide:end
  // clang-format on
}

void ownValue(flecs::entity page) {
  forgetTemplates(page.world(), {"Note"});
  // clang-format off
  // guide:begin own-value
  const flecs::entity note = plum::makeTemplate(
      page.world(), "Note", plum::LayoutContainer{.padding = glm::vec4{12}},
      plum::surface(plum::ThemeColor::Surface));
  plum::makeLabel(note, "A note");

  plum::instantiate(page, note);
  const flecs::entity special = plum::instantiate(page, note);
  special.ensure<plum::Themed>().box = plum::ThemeColor::Accent;
  special.modified<plum::Themed>();

  plum::makeButton(page, "Change the template").observe<plum::Click>([note](plum::Click&) {
    note.ensure<plum::Themed>().box = plum::ThemeColor::Danger;
    plum::templateChanged(note);
  });
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> templates() {
  return {
      {"a-template", "Three tags made from one template, and a button that paints it", tags},
      {"a-variant", "A plain label and an urgent one, which is red", variant},
      {"own-value", "Two notes from one template; the second has a color of its own", ownValue},
  };
}

}  // namespace tutorial
