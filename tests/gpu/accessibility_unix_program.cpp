// SPDX-License-Identifier: MPL-2.0
// A program with an accessible window, for tests/gpu/accessibility_unix_client.py to read and
// use over AT-SPI (Linux). Says on its output what happens to it. Ends when its button "Quit"
// is pressed, else after a minute with an error; with --alone after some frames, connected to
// nobody.
#include <gmock/gmock.h>

#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include <flecs.h>
#include <fruit/fruit.h>
#include <glm/glm.hpp>

#include "mocks.hpp"
#include "plum/accessibility/accessibility_component.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/text/slug_font_data.hpp"
#include "test_paths.hpp"

namespace {

using namespace plum;
using Clock = std::chrono::steady_clock;

fruit::Component<IWindow, IAccessibility> getComponent() {
  return fruit::createComponent()
      .registerProvider([] {
        return WindowConfig{.title = "PLUM reader test", .width = 400, .height = 300, .visible = false, .position = glm::vec2{40, 50}};
      })
      .install(getWindowComponent)
      .install(getAccessibilityComponent);
}

void say(const std::string& line) {
  std::printf("program: %s\n", line.c_str());
  std::fflush(stdout);
}

int run(bool alone) {
  fruit::Injector<IWindow, IAccessibility> injector{getComponent};
  auto* window = injector.get<IWindow*>();
  auto* access = injector.get<IAccessibility*>();

  const auto font = std::make_shared<SlugFont>(
      FontFace{plum::testing_support::testAssets() / "fonts" / "Inter-Regular.ttf"});
  ::testing::NiceMock<testing_support::MockRenderer> renderer;
  ON_CALL(renderer, font(::testing::_)).WillByDefault(::testing::Return(font));
  ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{400, 300}));
  ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(window->contentScale()));

  flecs::world world;
  UiSystem ui{world, nullptr};
  ui.setAccessibility(access);
  const flecs::entity root = world.entity().set<Transform2D>({});
  const flecs::entity column =
      spawn(root, Transform2D{.position = {20, 30}},
            LayoutContainer{.direction = LayoutDirection::Column, .gap = 4, .align = LayoutAlign::Stretch},
            LayoutItem{SizeRule::fixed(300), SizeRule::fit()});
  const flecs::entity status = spawn(column, TextVisual{.text = "not pressed"});
  int presses = 0;
  makeButton(column, "Press me").observe<Click>([&presses, status](Click&) {
    ++presses;
    say("pressed");
    status.ensure<TextVisual>().text = "pressed " + std::to_string(presses);
    status.modified<TextVisual>();
  });
  const flecs::entity field =
      spawn(column, TextField{.text = "one two\nthree\nfour\nfive\nsix", .multiline = true, .rows = 2});
  field.ensure<TextFieldState>().editor.moveTo(0, false);
  spawn(column, TreeView{.items = {{.key = 1, .label = "Fruit", .hasChildren = true},
                                   {.key = 2, .label = "Apple", .depth = 1},
                                   {.key = 3, .label = "Pear", .depth = 1},
                                   {.key = 4, .label = "Bread"}},
                         .expanded = {1}});
  bool quit = false;
  makeButton(column, "Quit").observe<Click>([&quit](Click&) { quit = true; });

  const glm::vec2 place = window->screenPosition();
  say("window at " + std::to_string(place.x) + " " + std::to_string(place.y));
  bool connected = false;
  bool scrolled = false;
  const Clock::time_point start = Clock::now();
  const auto running = [&](int frame) {
    return !quit && (alone ? frame < 60 : Clock::now() - start < std::chrono::minutes{1});
  };
  for (int frame = 0; running(frame); ++frame) {
    window->waitEvents(0.02);
    window->pollEvents();
    ui.update(root, {.pointer = {}, .window = window}, renderer);
    if (access->active() != connected) {
      connected = access->active();
      say(connected ? "a reader connected" : "the reader is gone");
    }
    if (!scrolled && field.get<TextFieldState>().scroll.y > 0.0F) {
      scrolled = true;
      say("the text scrolled");
    }
  }
  say(quit ? "quit" : "ran out of time");
  if (alone) {
    return connected ? 1 : 0;
  }
  return quit ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    return run(argc > 1 && std::string_view{argv[1]} == "--alone");
  } catch (const std::exception& error) {
    std::fprintf(stderr, "program: %s\n", error.what());
    return 2;
  }
}
