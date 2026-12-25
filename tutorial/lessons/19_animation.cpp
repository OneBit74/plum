// SPDX-License-Identifier: MIT-0
// The code of lesson 19 (see lessons.hpp). The app's animations are in examples/tasks.
#include "plum/core/state.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "lessons.hpp"
#include "tasks_app.hpp"

namespace tutorial {
namespace {

void aTween(flecs::entity page) {
  // clang-format off
  // guide:begin a-tween
  const flecs::entity box = plum::spawn(
      page, plum::LayoutItem{plum::SizeRule::fixed(60), plum::SizeRule::fixed(60)},
      plum::surface(plum::ThemeColor::Accent, plum::ThemeRadius::Control));

  plum::makeButton(page, "Pop").observe<plum::Click>([box](plum::Click&) {
    plum::animate(box, plum::Tween{.field = plum::field(&plum::Transform2D::scale),
                                   .to = glm::vec2{1, 1}, .from = glm::vec2{0, 0},
                                   .seconds = 0.4F, .ease = plum::ease::outBack});
  });
  // guide:end
  // clang-format on
}

void aTransition(flecs::entity page) {
  // clang-format off
  // guide:begin a-transition
  const flecs::entity box = plum::spawn(
      page, plum::LayoutItem{plum::SizeRule::fixed(120), plum::SizeRule::fixed(40)},
      plum::BoxVisual{.color = {0.25F, 0.65F, 0.35F, 1}, .cornerRadii = glm::vec4{8}});
  plum::animate(box, plum::Transition{.field = plum::field(&plum::BoxVisual::color)});

  const plum::State<bool> red{false};
  plum::bindWith<plum::BoxVisual>(box, [red](plum::BoxVisual& shown) {
    shown.color = red.get() ? glm::vec4{0.8F, 0.25F, 0.2F, 1}
                            : glm::vec4{0.25F, 0.65F, 0.35F, 1};
  });
  plum::makeButton(page, "Change").observe<plum::Click>([red](plum::Click&) {
    red.set(!red.get());
  });
  // guide:end
  // clang-format on
}

void animatedTodo(flecs::entity page) { runTasksApp(page, {"Water the plants", "Pay the rent", "Call Ada"}); }

void pulse(flecs::entity page) {
  // clang-format off
  // guide:begin pulse
  const flecs::entity dot = plum::spawn(
      page, plum::LayoutItem{plum::SizeRule::fixed(16), plum::SizeRule::fixed(16)},
      plum::surface(plum::ThemeColor::Danger, plum::ThemeRadius::Round));
  plum::animate(dot, plum::Tween{.field = plum::field(&plum::Transform2D::scale),
                                 .to = glm::vec2{1.4F, 1.4F}, .seconds = 0.6F,
                                 .repeat = -1, .yoyo = true});
  // guide:end
  // clang-format on
}

}  // namespace

std::vector<Example> animation() {
  return {
      {"animated-todo", "The to-do app with three tasks", animatedTodo},
      {"a-tween", "A box and a button that lets it pop up", aTween},
      {"a-transition", "A green box and a button that changes its color", aTransition},
      {"pulse", "A red dot", pulse},
  };
}

}  // namespace tutorial
