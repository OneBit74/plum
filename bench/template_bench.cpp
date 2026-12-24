// SPDX-License-Identifier: MPL-2.0
// Measures templates without a window or a GPU: what instances, template changes and idle
// frames cost, and whether variants (makeVariant) add to it.
//
//   ./build/release/bench/template_bench [repeats]
//
// Each line is the median over the repeats (default 21), in microseconds and, on a Mac, in
// thousands of instructions, which other programs and the processor's clock do not change:
// compare those. The template is
// a card of 12 entities; "unrelated" instances are of another template that never changes.
#ifdef __APPLE__
#include <libproc.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

#include <flecs.h>

#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui.hpp"

namespace {

using namespace plum;
using Clock = std::chrono::steady_clock;

int repeats = 21;

struct Cost {
  double microseconds{0.0};
  double instructions{0.0};  // thousands
};

double instructionsSoFar() {
#ifdef __APPLE__
  rusage_info_v4 usage{};
  if (proc_pid_rusage(getpid(), RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*>(&usage)) == 0) {
    return static_cast<double>(usage.ri_instructions) / 1000.0;
  }
#endif
  return 0.0;
}

Cost costOf(const std::function<void()>& run) {
  const double before = instructionsSoFar();
  const auto start = Clock::now();
  run();
  const auto end = Clock::now();
  return {.microseconds = std::chrono::duration<double, std::micro>(end - start).count(),
          .instructions = instructionsSoFar() - before};
}

// The median, for one of the `runs` each cost was measured over.
void print(const std::string& what, const std::vector<Cost>& costs, double runs = 1.0) {
  const auto median = [&](double Cost::* member) {
    std::vector<double> values;
    std::ranges::transform(costs, std::back_inserter(values), member);
    std::ranges::sort(values);
    return values[values.size() / 2] / runs;
  };
  std::printf("%-58s %12.3f us %12.3f k\n", what.c_str(), median(&Cost::microseconds), median(&Cost::instructions));
}

// 12 entities: the card, a header with a title and three buttons with labels, a text, a footer with a note.
flecs::entity makeCard(const flecs::world& world, const std::string& name) {
  const flecs::entity card =
      makeTemplate(world, name, LayoutContainer{.direction = LayoutDirection::Column, .gap = 4.0F},
                   BoxVisual{.size = {200, 120}}, Themed{.box = ThemeColor::Raised});
  const flecs::entity header = spawn(card, LayoutContainer{.gap = 4.0F}, Part{"header"});
  spawn(header, TextVisual{.text = "Title", .size = 14}, Themed{.text = ThemeColor::Text}, Part{"title"});
  for (int i = 0; i < 3; ++i) {
    const flecs::entity button = spawn(header, LayoutContainer{.padding = {8, 2, 8, 2}}, BoxVisual{},
                                       Themed{.box = ThemeColor::Field, .interactive = true}, Interactive{},
                                       Part{"button" + std::to_string(i)});
    spawn(button, TextVisual{.text = "Go", .size = 13}, Themed{.text = ThemeColor::Text}, Part{"label" + std::to_string(i)});
  }
  spawn(card, TextVisual{.text = "Some text", .size = 13, .wrap = true}, Part{"text"});
  const flecs::entity footer = spawn(card, LayoutContainer{}, Part{"footer"});
  spawn(footer, TextVisual{.text = "Footer", .size = 11}, Part{"note"});
  return card;
}

struct Scene {
  flecs::world world;
  UiSystem ui{world};
  flecs::entity root = world.entity().set<Transform2D>({}).set<LayoutContainer>({});
};

void change(flecs::entity templ, int step) {
  templ.ensure<BoxVisual>().size.x = 200.0F + static_cast<float>(step % 2 + 1);
  templateChanged(templ);
}

void measureInstances(const std::string& what, const std::function<flecs::entity(flecs::world&)>& make) {
  Scene scene;
  const flecs::entity templ = make(scene.world);
  std::vector<Cost> times;
  for (int i = 0; i < repeats; ++i) {
    std::vector<flecs::entity> made;
    times.push_back(costOf([&] {
      for (int n = 0; n < 100; ++n) {
        made.push_back(instantiate(scene.root, templ));
      }
    }));
    for (const flecs::entity e : made) {
      e.destruct();
    }
  }
  print("instantiate, " + what, times, 100.0);
}

void measureChange(int instances, int unrelated) {
  Scene scene;
  const flecs::entity card = makeCard(scene.world, "Card");
  const flecs::entity other = makeCard(scene.world, "Other");
  for (int i = 0; i < instances; ++i) {
    instantiate(scene.root, card);
  }
  for (int i = 0; i < unrelated; ++i) {
    instantiate(scene.root, other);
  }
  std::vector<Cost> times;
  for (int i = 0; i < repeats; ++i) {
    change(card, i);
    times.push_back(costOf([&] { syncTemplates(scene.world); }));
  }
  print("change, " + std::to_string(instances) + " instances, " + std::to_string(unrelated) + " unrelated",
        times);
}

// One change of a base with variants, each with an instance, among instances of another template.
void measureVariants(int variants, int unrelated) {
  Scene scene;
  const flecs::entity card = makeCard(scene.world, "Card");
  const flecs::entity other = makeCard(scene.world, "Other");
  for (int i = 0; i < variants; ++i) {
    instantiate(scene.root, makeVariant(scene.world, "Variant" + std::to_string(i), card));
  }
  for (int i = 0; i < unrelated; ++i) {
    instantiate(scene.root, other);
  }
  std::vector<Cost> times;
  for (int i = 0; i < repeats; ++i) {
    change(card, i);
    times.push_back(costOf([&] { syncTemplates(scene.world); }));
  }
  print("change, " + std::to_string(variants) + " variants with an instance, " + std::to_string(unrelated) + " unrelated",
        times);
}

// One change of a template among instances of another one that has a behavior: with the look
// at behaviors that follows the sync. `structure`: an entity comes or goes, which can give
// the instances other parts; else a value changes.
void measureBehaviors(int unrelated, bool structure) {
  struct Parts {
    PartRef title{"title"};
    PartRef note{"note"};
  };
  Scene scene;
  behavior<Parts>(scene.world, "bench", [](flecs::entity, const Parts&) {});
  const flecs::entity card = makeCard(scene.world, "Card");
  const flecs::entity other = makeCard(scene.world, "Other");
  other.set<Behaviors>({.names = {"bench"}});
  instantiate(scene.root, card);
  for (int i = 0; i < unrelated; ++i) {
    instantiate(scene.root, other);
  }
  updateBehaviors(scene.world);
  std::vector<Cost> times;
  for (int i = 0; i < repeats; ++i) {
    if (!structure) {
      change(card, i);
    } else if (const flecs::entity badge = part(card, "badge"); badge.is_valid()) {
      badge.destruct();
      templateChanged(card);
    } else {
      spawn(card, BoxVisual{}, Part{"badge"});
      templateChanged(card);
    }
    times.push_back(costOf([&] {
      syncTemplates(scene.world);
      updateBehaviors(scene.world);
    }));
  }
  print((structure ? "change of parts, " : "change, ") + std::string{"1 instance, "} + std::to_string(unrelated) +
            " unrelated with behaviors",
        times);
}

void measureIdle() {
  Scene scene;
  const flecs::entity card = makeCard(scene.world, "Card");
  for (int i = 0; i < 100; ++i) {
    instantiate(scene.root, card);
  }
  syncTemplates(scene.world);
  std::vector<Cost> times;
  for (int i = 0; i < repeats; ++i) {
    times.push_back(costOf([&] {
      for (int n = 0; n < 100000; ++n) {
        syncTemplates(scene.world);
      }
    }));
  }
  print("idle sync, 100 instances", times, 100000.0);
}

void measureMaking(bool variant) {
  std::vector<Cost> times;
  for (int i = 0; i < repeats; ++i) {
    Scene scene;
    const flecs::entity base = makeCard(scene.world, "Base");
    times.push_back(costOf([&] {
      for (int n = 0; n < 50; ++n) {
        const std::string name = "Card" + std::to_string(n);
        variant ? makeVariant(scene.world, name, base) : makeCard(scene.world, name);
      }
    }));
  }
  print(variant ? "make a variant" : "make a template", times, 50.0);
}

// A template group enabled and disabled in turn. Its version differs in one value, or its
// buttons are gone and eight texts are there instead.
void measureSwitch(int instances, bool structure) {
  Scene scene;
  const flecs::entity card = makeCard(scene.world, "Card");
  const flecs::entity group = makeTemplateGroup(scene.world, "Group");
  const flecs::entity other = makeGroupVariant(group, card);
  if (structure) {
    part(other, "header").destruct();
    const flecs::entity body = spawn(other, LayoutContainer{}, Part{"body"});
    for (int i = 0; i < 8; ++i) {
      spawn(body, TextVisual{.text = "Text"}, Part{"text" + std::to_string(i)});
    }
  } else {
    other.set<Themed>({.box = ThemeColor::Field});
  }
  for (int i = 0; i < instances; ++i) {
    instantiate(scene.root, card);
  }
  syncTemplates(scene.world);
  std::vector<Cost> times;
  for (int i = 0; i < repeats; ++i) {
    enableTemplateGroup(group, i % 2 == 0);
    times.push_back(costOf([&] { syncTemplates(scene.world); }));
  }
  print("switch a group, " + std::string{structure ? "other structure, " : "one value, "} + std::to_string(instances) +
            " instances",
        times);
}

// writeTemplate() of one that contains a template of which a group's version is shown: the
// regular one is brought back for it (the Inspector looks for unsaved changes this way).
void measureWriting(bool shown) {
  Scene scene;
  const flecs::entity card = makeCard(scene.world, "Card");
  const flecs::entity group = makeTemplateGroup(scene.world, "Group");
  part(makeGroupVariant(group, card), "header").destruct();
  const flecs::entity list = makeTemplate(scene.world, "List", LayoutContainer{});
  for (int i = 0; i < 10; ++i) {
    instantiate(list, card);
  }
  for (int i = 0; i < 100; ++i) {
    instantiate(scene.root, list);
  }
  enableTemplateGroup(group, shown);
  syncTemplates(scene.world);
  std::vector<Cost> times;
  for (int i = 0; i < repeats; ++i) {
    times.push_back(costOf([&] { (void)writeTemplate(list); }));
  }
  print(std::string{"write a template of 10 instances, their group "} + (shown ? "shown" : "not shown"), times);
}

}  // namespace

int main(int argc, char** argv) try {
  repeats = argc > 1 ? std::max(1, std::atoi(argv[1])) : repeats;
  measureInstances("template", [](const flecs::world& world) { return makeCard(world, "Card"); });
  measureInstances("variant", [](const flecs::world& world) { return makeVariant(world, "V", makeCard(world, "Card")); });
  measureInstances("variant of a variant of a variant", [](const flecs::world& world) {
    return makeVariant(world, "V3", makeVariant(world, "V2", makeVariant(world, "V", makeCard(world, "Card"))));
  });
  measureIdle();
  measureChange(1, 0);
  measureChange(100, 0);
  measureChange(1, 1000);
  for (const int variants : {1, 10, 100}) {
    measureVariants(variants, 1000);
  }
  measureBehaviors(1000, false);
  measureBehaviors(1000, true);
  measureMaking(false);
  measureMaking(true);
  for (const int instances : {1, 100, 1000}) {
    measureSwitch(instances, false);
    measureSwitch(instances, true);
  }
  measureWriting(false);
  measureWriting(true);
  return EXIT_SUCCESS;
} catch (...) {
  std::fputs("template_bench: stopped by an exception\n", stderr);
  return EXIT_FAILURE;
}
