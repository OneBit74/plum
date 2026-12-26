// SPDX-License-Identifier: MPL-2.0
// examples/gravity: windows with a Body fall, stack, turn around their center of mass and hang
// from the pointer; one that rests is not touched, whatever the others do.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "dial.hpp"
#include "gravity.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;

class GravityTest : public testing_support::UiFixture {
 protected:
  GravityTest() : UiFixture({720, 560}) {}
  void SetUp() override {
    gravity::registerDials(world);
    gravity::registerPhysics(world);
  }

  // A window of 160 x 80.
  flecs::entity body(glm::vec2 position, float rotation = 0) {
    const flecs::entity window = makeWindow(root, {.draggable = false, .shadow = false});
    return compose(window, Transform2D{.position = position, .rotation = rotation},
                   LayoutItem{.width = SizeRule::fixed(160), .height = SizeRule::fixed(80)},
                   StackingContext{.keepInView = false}, gravity::Body{});
  }
  // A small part of `mass` with its middle at `at`.
  static void weight(flecs::entity window, glm::vec2 at, float mass) {
    spawn(window, floatingAt(at), BoxVisual{.size = {4, 4}}, gravity::Weight{.mass = mass});
  }
  void run(float seconds, const PointerState& pointer = {}) {
    for (int i = 0; i < static_cast<int>(std::lround(seconds * 60)); ++i) {
      now_ += 1.0 / 60;
      uiSeconds = static_cast<float>(now_);
      gravity::simulate(world, {720, 560}, now_);
      frame(pointer);
      if (UiSystem::nextFrameIn(world) > 0) {
        restedAt_ = now_;
      }
    }
  }
  // The button whose label has this text.
  flecs::entity button(const std::string& text) {
    flecs::entity found;
    world.each([&](flecs::entity e, const TextVisual& label) {
      if (label.text == text) {
        found = e.parent();
      }
    });
    return found;
  }
  static glm::vec2 inRoom(flecs::entity e, glm::vec2 local) {
    return transformPoint(affine2D(e.get<Transform2D>().position, e.get<Transform2D>().rotation), local);
  }
  static glm::vec2 centerOfMass(flecs::entity e) { return inRoom(e, e.get<gravity::Body>().center); }
  // The highest and lowest corner.
  static std::pair<float, float> heights(flecs::entity e) {
    const glm::vec2 size = e.get<LayoutRect>().size;
    const std::array<float, 4> y{inRoom(e, {0, 0}).y, inRoom(e, {size.x, 0}).y, inRoom(e, {0, size.y}).y, inRoom(e, size).y};
    const auto [least, most] = std::ranges::minmax(y);
    return {least, most};
  }
  // Whether the program would have stopped drawing. The frames here go on all the same, and each
  // time that starts another half second of looking for movement.
  [[nodiscard]] bool resting() const { return now_ - restedAt_ < 0.6; }

 private:
  double now_{0};
  double restedAt_{-1};
};

TEST_F(GravityTest, AWindowFallsOntoTheFloorAndRests) {
  const flecs::entity window = body({100, 100});
  run(0.2F);
  EXPECT_GT(window.get<Transform2D>().position.y, 110);
  EXPECT_FALSE(resting());
  run(2);
  EXPECT_NEAR(heights(window).second, 560, 1);
  EXPECT_TRUE(resting());
}

TEST_F(GravityTest, WindowsStack) {
  std::vector<flecs::entity> stack;
  for (int i = 0; i < 6; ++i) {
    stack.push_back(body({200.0F + static_cast<float>(i % 2) * 20, 460.0F - static_cast<float>(i) * 100}));
  }
  run(4);
  EXPECT_TRUE(resting());
  for (int i = 0; i < 6; ++i) {
    EXPECT_NEAR(heights(stack[i]).second, 560 - 80 * i, 1 + i) << i;
    EXPECT_NEAR(stack[i].get<Transform2D>().rotation, 0, 0.01F) << i;
    EXPECT_NEAR(stack[i].get<Transform2D>().position.x, 200 + i % 2 * 20, 2) << i;
  }
}

TEST_F(GravityTest, TheCenterOfMassIsThatOfTheWeightsAndTheWindow) {
  const flecs::entity window = body({100, 480});
  run(0.1F);
  EXPECT_NEAR(window.get<gravity::Body>().center.x, 80, 0.01F);
  weight(window, {140, 40}, 1.28F * 3);  // the window itself: 160 * 80 / 10000 = 1.28
  run(0.1F);
  EXPECT_NEAR(window.get<gravity::Body>().center.x, (80 + 3 * 140) / 4.0F, 0.01F);
  EXPECT_NEAR(window.get<gravity::Body>().center.y, 40, 0.01F);
}

TEST_F(GravityTest, AWindowTipsWhenItsCenterOfMassIsNotSupported) {
  const flecs::entity support = body({100, 480});
  const flecs::entity light = body({160, 395});  // reaches 60 of its 160 pixels over the edge
  run(2);
  EXPECT_NEAR(light.get<Transform2D>().rotation, 0, 0.01F);
  EXPECT_TRUE(resting());

  weight(light, {150, 40}, 10);  // now it hangs over it
  run(3);
  EXPECT_NEAR(heights(light).second, 560, 1);
  EXPECT_GT(light.get<Transform2D>().rotation, 0.2F);
  EXPECT_NEAR(support.get<Transform2D>().rotation, 0, 0.01F);
}

TEST_F(GravityTest, AHeldWindowHangsWithItsCenterOfMassBelowThePointer) {
  const flecs::entity window = body({200, 300});
  weight(window, {140, 60}, 5);
  run(1.0F / 60);
  const glm::vec2 grip = inRoom(window, {15, 15});
  run(6, {.position = grip, .primaryDown = true});
  EXPECT_LT(glm::distance(inRoom(window, {15, 15}), grip), 4);  // still held there
  const glm::vec2 center = centerOfMass(window);
  EXPECT_NEAR(center.x, grip.x, 5);
  EXPECT_GT(center.y, grip.y + 50);

  // Turned as it is, it can be let go and taken again elsewhere.
  run(1.0F / 60, {.position = grip});
  EXPECT_FALSE(window.has<gravity::Grabbed>());
  const glm::vec2 other = inRoom(window, {15, 60});
  run(1.0F / 60, {.position = other, .primaryDown = true});
  ASSERT_TRUE(window.has<gravity::Grabbed>());
  EXPECT_LT(glm::distance(window.get<gravity::Grabbed>().point, {15, 60}), 6);
}

TEST_F(GravityTest, AWindowIsNotPulledThroughTheFloor) {
  const flecs::entity window = body({200, 480});
  run(1);
  const glm::vec2 grip = inRoom(window, {80, 20});
  run(0.1F, {.position = grip, .primaryDown = true});
  run(1, {.position = {grip.x, 3000}, .primaryDown = true});
  EXPECT_LT(heights(window).second, 575);
}

TEST_F(GravityTest, RestingWindowsStayExactlyWhereTheyAreWhileOthersMove) {
  const flecs::entity below = body({100, 480});
  const flecs::entity above = body({110, 390});
  run(2);
  ASSERT_TRUE(resting());
  const auto place = [](flecs::entity e) {
    const Transform2D& t = e.get<Transform2D>();
    return std::array{t.position.x, t.position.y, t.rotation};
  };
  const auto belowAt = place(below);
  const auto aboveAt = place(above);

  body({450, 0}, 0.4F);  // falls beside them
  for (int i = 0; i < 120; ++i) {
    run(1.0F / 60);
    EXPECT_EQ(place(below), belowAt) << i;  // to the bit: nothing of them is drawn again
    EXPECT_EQ(place(above), aboveAt) << i;
  }
}

TEST_F(GravityTest, AWindowFallsWhenItsSupportGoes) {
  const flecs::entity below = body({100, 480});
  const flecs::entity above = body({110, 390});
  run(2);
  below.destruct();
  run(2);
  EXPECT_NEAR(heights(above).second, 560, 1);
}

TEST_F(GravityTest, TheProgramsWindowsComeToRest) {
  gravity::buildWindows(root);
  run(8);
  EXPECT_TRUE(resting());
  int count = 0;
  world.each([&](flecs::entity e, const gravity::Body&) {
    ++count;
    EXPECT_GT(heights(e).first, 0);
    EXPECT_LT(heights(e).second, 562);
  });
  EXPECT_EQ(count, 6);
  // The knobs of sliders are heavy, and they are the engine's own entities.
  int knobs = 0;
  world.each([&](SliderKnob, const gravity::Weight&) { ++knobs; });
  EXPECT_EQ(knobs, 1);
}

TEST_F(GravityTest, CratesAreDroppedAndRemovedWithTheirButtons) {
  gravity::buildWindows(root);
  run(4);
  EXPECT_EQ(world.count<gravity::Body>(), 6);
  click(center(button("Drop another")));
  EXPECT_EQ(world.count<gravity::Body>(), 7);
  run(4);
  click(center(button("Remove")));
  EXPECT_EQ(world.count<gravity::Body>(), 6);
  run(1);
}

TEST_F(GravityTest, SlidingAHeavyKnobMovesTheCenterOfMass) {
  gravity::buildWindows(root);
  run(4);
  flecs::entity knob;
  world.each([&](flecs::entity e, SliderKnob) {
    if (e.parent().get<Slider>().knobSize > 20) {
      knob = e;
    }
  });
  const flecs::entity slider = knob.parent();
  const flecs::entity window = slider.parent();
  const float before = window.get<gravity::Body>().center.x;
  slider.set<Slider>({.value = 1, .knobSize = 24});
  run(0.1F);
  EXPECT_GT(window.get<gravity::Body>().center.x, before + 50);
}

TEST_F(GravityTest, TheDialSetsWhereThingsFall) {
  gravity::buildWindows(root);
  run(4);
  flecs::entity dial;
  world.each([&](flecs::entity e, const gravity::VectorDial&) { dial = e; });
  const glm::vec2 middle = center(dial);
  // Up, straight, past the rim: as strong as it gets. The window with the dial stays under the pointer.
  run(0.2F, {.position = middle + glm::vec2{0, -20}, .primaryDown = true});
  for (int i = 0; i < 60; ++i) {
    run(1.0F / 60, {.position = middle + glm::vec2{0, -100}, .primaryDown = true});
    ASSERT_LT(glm::distance(center(dial), middle), 6) << i;
  }
  const glm::vec2 up = world.get<gravity::Physics>().gravity;
  EXPECT_NEAR(up.x, 0, 300);
  EXPECT_NEAR(glm::length(up), 4000, 1);
  EXPECT_LT(up.y, 0);
  run(1.0F / 60, {.position = middle + glm::vec2{0, -100}});

  // Everything falls up and stays in the room; so does what is dropped then.
  run(3);
  for (int i = 0; i < 3; ++i) {
    click(center(button("Drop another")));
    run(2);
  }
  run(3);
  EXPECT_TRUE(resting());
  float highest = 560;
  world.each([&](flecs::entity e, const gravity::Body&) {
    highest = std::min(highest, heights(e).first);
    EXPECT_GT(heights(e).first, -3);
    EXPECT_LT(heights(e).second, 540);
  });
  EXPECT_LT(highest, 2);
  EXPECT_EQ(world.count<gravity::Body>(), 9);
}

TEST_F(GravityTest, TheDialMeansTheScreensDirectionsWhenItsWindowIsTurned) {
  const flecs::entity window = body({200, 200}, 1.2F);
  window.remove<gravity::Body>();
  const flecs::entity dial = gravity::makeVectorDial(window, {.value = {0, 1}, .max = 2}, "Force");
  run(0.1F);
  const glm::vec2 middle = center(dial);
  // The arrow, a child, points down on the screen.
  const auto arrow = [&] {
    glm::vec2 along{0};
    dial.children([&](flecs::entity part) {
      if (part.has<PathVisual>()) {
        along = glm::vec2{part.get<WorldTransform2D>().matrix[0]};
      }
    });
    return along;
  };
  EXPECT_NEAR(arrow().y, 1, 0.001F);

  run(0.1F, {.position = middle + glm::vec2{21, 0}, .primaryDown = true});  // half way to the right
  EXPECT_NEAR(dial.get<gravity::VectorDial>().value.x, 1, 0.01F);
  EXPECT_NEAR(dial.get<gravity::VectorDial>().value.y, 0, 0.01F);
  EXPECT_NEAR(arrow().x, 1, 0.001F);
  run(0.1F, {.position = middle + glm::vec2{1, 1}, .primaryDown = true});
  EXPECT_EQ(dial.get<gravity::VectorDial>().value, glm::vec2(0));
  run(0.1F, {.position = middle});

  // It has the focus now: the arrow keys go by the screen too.
  press(Key::Up);
  EXPECT_NEAR(dial.get<gravity::VectorDial>().value.y, -0.1F, 0.001F);
  press(Key::Home);
  EXPECT_EQ(dial.get<gravity::VectorDial>().value, glm::vec2(0));

  // The dial is round: its square's corner is not part of it.
  click(transformPoint(dial.get<WorldTransform2D>().matrix, {4, 4}));
  EXPECT_EQ(dial.get<gravity::VectorDial>().value, glm::vec2(0));
}

}  // namespace
