#include "my_widgets/rating.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

#include "plum/core/state.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/bindings.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

#include "my_widgets_templates.hpp"  // made by plum_add_templates (CMakeLists.txt)

namespace my_widgets {
namespace {

// Tag on the world: install() was called.
struct Installed {};

// The user's choice: only this emits ValueChanged, not what the program sets.
void choose(flecs::entity rating, int value) {
  Rating& r = rating.ensure<Rating>();
  value = std::clamp(value, 0, std::max(r.max, 0));
  if (value == r.value) {
    return;
  }
  r.value = value;
  rating.modified<Rating>();
  rating.emit<plum::ValueChanged>({static_cast<double>(value)});
}

void onKey(flecs::entity rating, plum::KeyInput& input) {
  const plum::KeyModifiers& held = input.event.modifiers;
  if (input.event.action == plum::KeyAction::Release || held.control || held.alt || held.super) {
    return;
  }
  const Rating now = rating.get<Rating>();
  // The arrows along the row, also when it is turned.
  if (const std::optional<plum::LocalArrow> arrow = plum::localArrow(rating, input.event.key)) {
    if (arrow->axis != 0) {
      return;
    }
    choose(rating, now.value + (arrow->sign > 0.0F ? 1 : -1));
  } else if (input.event.key == plum::Key::Home) {
    choose(rating, 0);
  } else if (input.event.key == plum::Key::End) {
    choose(rating, now.max);
  } else {
    return;
  }
  input.handled = true;
}

flecs::entity makeStar(flecs::entity rating, int number, const plum::State<int>& value) {
  const flecs::entity star = plum::spawn(
      rating, plum::ImageVisual{.path = "my-widgets/star.png"}, plum::Themed{},
      plum::LayoutItem{.width = plum::SizeRule::fixed(24), .height = plum::SizeRule::fixed(24)},
      plum::Interactive{}, plum::FocusesParent{});
  plum::bindWith<plum::Themed>(star, [number, value](plum::Themed& themed) {
    themed.image = number <= value.get() ? plum::ThemeColor::Accent : plum::ThemeColor::Border;
  });
  star.observe<plum::Click>([rating, number](plum::Click& click) {
    choose(rating, number);
    click.handled = true;
  });
  return star;
}

struct NoParts {};  // the template needs no parts with names

// What a rating does. It runs once for every instance of a template that names it. Bindings
// keep what is shown in step with the component, whoever changes it.
void addRating(flecs::entity rating, const NoParts& /*parts*/) {
  const Rating now = rating.get<Rating>();
  const plum::State<int> value{now.value};
  const plum::State<int> max{now.max};
  plum::bind(rating, &Rating::value, value);
  plum::bind(rating, &Rating::max, max);

  const plum::State<std::vector<int>> numbers;
  plum::effect(rating, [max, numbers](flecs::entity) {
    std::vector<int> all(static_cast<std::size_t>(std::max(max.get(), 0)));
    std::iota(all.begin(), all.end(), 1);
    numbers.set(std::move(all));
  });
  plum::bindEach(
      rating, numbers, [](int number) { return number; },
      [value](flecs::entity row, const plum::State<int>& number) { return makeStar(row, number.peek(), value); });

  // What screen readers say, and what they may ask for.
  plum::bindWith<plum::Accessible>(rating, [value, max](plum::Accessible& accessible) {
    accessible.number = value.get();
    accessible.minimum = 0;
    accessible.maximum = max.get();
    accessible.step = 1;
  });
  rating.observe<plum::AdjustRequested>([](flecs::entity self, plum::AdjustRequested& asked) {
    choose(self, asked.value ? static_cast<int>(std::lround(*asked.value)) : self.get<Rating>().value + asked.steps);
  });
  rating.observe<plum::KeyInput>([](flecs::entity self, plum::KeyInput& input) { onKey(self, input); });
}

}  // namespace

std::vector<plum::TemplateProblem> install(const flecs::world& world) {
  if (world.has<Installed>()) {
    return {};
  }
  world.add<Installed>();
  // The Inspector shows and edits what is described here; so do template files.
  plum::reflect<Rating>(world, plum::ComponentRole::Editable, "My widgets")
      .member(&Rating::value, "value")
      .member(&Rating::max, "max");
  plum::behavior<NoParts>(world, "my-widgets/rating", addRating);
  return plum::defineTemplates(world, my_widgets_templates());
}

const plum::TemplateFolder& templates() { return my_widgets_templates(); }

flecs::entity makeRating(flecs::entity parent, Rating rating) {
  return plum::instantiate(parent, plum::findTemplate(parent.world(), "my-widgets/Rating"), rating);
}

}  // namespace my_widgets
