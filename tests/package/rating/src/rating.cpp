// SPDX-License-Identifier: MPL-2.0
#include "acme/rating/rating.hpp"

#include <algorithm>
#include <numeric>
#include <string>
#include <utility>

#include "acme_rating_templates.hpp"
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

namespace acme::rating {
namespace {

// World singleton: what install() was given.
struct Installed {
  std::string star;
  // Themed has no role for an image's tint, so the stars follow the theme through this.
  plum::State<int> themeChanges{0};
};

// The user's choice.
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
  switch (input.event.key) {
    case plum::Key::Left:
    case plum::Key::Down:
      choose(rating, now.value - 1);
      break;
    case plum::Key::Right:
    case plum::Key::Up:
      choose(rating, now.value + 1);
      break;
    case plum::Key::Home:
      choose(rating, 0);
      break;
    case plum::Key::End:
      choose(rating, now.max);
      break;
    default:
      return;
  }
  input.handled = true;
}

flecs::entity makeStar(flecs::entity rating, int number, const plum::State<int>& value) {
  const flecs::world world = rating.world();
  const Installed& installed = world.get<Installed>();
  const flecs::entity star = plum::spawn(
      rating, plum::ImageVisual{.path = installed.star},
      plum::LayoutItem{.width = plum::SizeRule::fixed(24), .height = plum::SizeRule::fixed(24)}, plum::Interactive{});
  plum::bindWith<plum::ImageVisual>(star, [=, changes = installed.themeChanges](plum::ImageVisual& image) {
    (void)changes.get();
    image.tint = plum::themeOf(star.world())[number <= value.get() ? plum::ThemeColor::Accent : plum::ThemeColor::Border];
  });
  // On the star, not on the rating: a click there may also be the Enter key's or a screen reader's.
  star.observe<plum::Click>([rating, number](plum::Click& click) {
    plum::requestFocus(rating.world(), rating);  // the press on the star took it away
    choose(rating, number);
    click.handled = true;
  });
  return star;
}

struct NoParts {};

void addRating(flecs::entity rating, const NoParts& /*parts*/) {
  const Rating now = rating.get<Rating>();
  const plum::State<int> value{now.value};
  const plum::State<int> max{now.max};
  const plum::State<std::vector<int>> numbers;
  plum::bind(rating, &Rating::value, value);
  plum::bind(rating, &Rating::max, max);
  plum::effect(rating, [=](flecs::entity) {
    std::vector<int> all(static_cast<std::size_t>(std::max(max.get(), 0)));
    std::iota(all.begin(), all.end(), 1);
    numbers.set(std::move(all));
  });
  plum::bindEach(
      rating, numbers, [](int number) { return number; },
      [value](flecs::entity row, const plum::State<int>& number) { return makeStar(row, number.peek(), value); });
  // Accessible has no value or range of its own: they go into the name.
  plum::bindWith<plum::Accessible>(rating, [=](plum::Accessible& accessible) {
    accessible.name = "Rating, " + std::to_string(value.get()) + " of " + std::to_string(max.get());
  });
  rating.observe<plum::KeyInput>([rating](plum::KeyInput& input) { onKey(rating, input); });
}

}  // namespace

std::vector<plum::TemplateProblem> install(const flecs::world& world, const Config& config) {
  if (world.has<Installed>()) {
    return {};
  }
  const Installed installed{.star = (config.assets.empty() ? ACME_RATING_ASSETS_DIR : config.assets) + "/star.png"};
  world.set<Installed>(installed);
  world.observer<const plum::Theme>().event(flecs::OnSet).each([changes = installed.themeChanges](const plum::Theme&) { changes.set(changes.peek() + 1); });
  plum::reflect<Rating>(world, plum::ComponentRole::Editable, "Acme")
      .member(&Rating::value, "value")
      .member(&Rating::max, "max");
  plum::behavior<NoParts>(world, "acme-rating/rating", addRating);
  return plum::defineTemplates(world, acme_rating_templates());
}

flecs::entity makeRating(flecs::entity parent, Rating rating) {
  return plum::instantiate(parent, plum::findTemplate(parent.world(), "acme-rating/Rating"), rating);
}

}  // namespace acme::rating
