// SPDX-License-Identifier: MPL-2.0
// examples/gravity with the real renderer: only the area around what moves is drawn again.
#include <algorithm>
#include <map>

#include "gpu_app.hpp"
#include "dial.hpp"
#include "gravity.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/render/affine2d.hpp"

namespace {

using namespace plum;

class GravityGpuTest : public testing_support::GpuAppTest {
 protected:
  GravityGpuTest() : GpuAppTest("gravity test", 720, 560) {}
  void step(const PointerState& pointer = {}) {
    seconds_ += 1.0 / 60;
    gravity::simulate(root.world(), renderer->viewportSize(), seconds_);
    frame(pointer);
  }

 private:
  double seconds_{0};
};

TEST_F(GravityGpuTest, WindowsThatRestAreNotDrawn) {
  flecs::world world = root.world();
  gravity::registerDials(world);
  gravity::registerPhysics(world);
  spawn(root, LayoutContainer{}, surface(ThemeColor::Field));
  gravity::buildWindows(root);
  for (int i = 0; i < 60 * 8; ++i) {
    step();
  }
  EXPECT_FALSE(renderer->stats().presented);  // all rest: nothing is drawn at all

  // A crate falls beside the others: at most its own place, before and after.
  gravity::dropCrate(root, 0, {560, -120});
  float most = 0;
  int drawn = 0;
  for (int i = 0; i < 35; ++i) {
    step();
    if (renderer->stats().presented) {
      ++drawn;
      most = std::max(most, renderer->stats().redrawnFraction);
    }
  }
  EXPECT_GT(drawn, 5);
  EXPECT_LT(most, 0.12F);
}

TEST_F(GravityGpuTest, ADraggedWindowIsDrawnWithoutTheOthers) {
  flecs::world world = root.world();
  gravity::registerDials(world);
  gravity::registerPhysics(world);
  spawn(root, LayoutContainer{}, surface(ThemeColor::Field));
  gravity::buildWindows(root);
  for (int i = 0; i < 60 * 8; ++i) {
    step();
  }
  // The window at the right, which touches no other: up and swinging.
  flecs::entity held;
  std::map<flecs::entity_t, Transform2D> places;
  world.each([&](flecs::entity e, const gravity::Body&, const Transform2D& place) {
    places[e.id()] = place;
    if (held.id() == 0 || place.position.x > held.get<Transform2D>().position.x) {
      held = e;
    }
  });
  const glm::vec2 grip = transformPoint(held.get<WorldTransform2D>().matrix, {held.get<LayoutRect>().size.x - 15, 15});
  PointerState pointer{.position = grip, .inside = true};
  step(pointer);
  pointer.primaryDown = true;
  float most = 0;
  int drawn = 0;
  for (int i = 0; i < 90; ++i) {
    pointer.position = glm::mix(grip, glm::vec2{600, 60}, std::min(1.0F, static_cast<float>(i) / 40));
    step(pointer);
    if (renderer->stats().presented) {
      ++drawn;
      most = std::max(most, renderer->stats().redrawnFraction);
    }
  }
  EXPECT_GT(drawn, 40);
  EXPECT_LT(most, 0.25F);
  world.each([&](flecs::entity e, const gravity::Body&, const Transform2D& place) {
    if (e == held) {
      EXPECT_LT(place.position.y, 300);
      return;
    }
    EXPECT_EQ(place.position, places[e.id()].position);
    EXPECT_EQ(place.rotation, places[e.id()].rotation);
  });
}

}  // namespace
