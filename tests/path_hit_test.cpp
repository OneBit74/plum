// SPDX-License-Identifier: MPL-2.0
// hitsPath: what the pointer takes of a path is what drawPath draws of it.
#include <gtest/gtest.h>

#include <algorithm>
#include <numbers>
#include <string>
#include <vector>

#include "curve_reference.hpp"
#include "draw_list.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/render/affine2d.hpp"
#include "plum/render/path.hpp"
#include "plum/render/stroke.hpp"

namespace {

using namespace plum;

// The pixels whose centers hitsPath takes are those the stroke covers by more than half (the
// shader's CPU port), but for partly covered ones.
void expectHitsWhatIsDrawn(const Path& path, const Stroke& stroke, const glm::mat3& transform, const std::string& what) {
  constexpr int kSize = 130;
  DrawList list;
  list.addStroke({.path = &path, .stroke = stroke, .transform = transform});
  list.build();
  const curve_reference::Image image = curve_reference::render(list, kSize, kSize);
  int wrong = 0;
  int hits = 0;
  for (int y = 0; y < kSize; ++y) {
    for (int x = 0; x < kSize; ++x) {
      const glm::vec2 at{static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F};
      const bool hit = hitsPath(path, false, &stroke, transformPoint(glm::inverse(transform), at));
      const float drawn = image.at(x, y).a;
      hits += hit ? 1 : 0;
      wrong += (hit && drawn < 0.02F) || (!hit && drawn > 0.98F) ? 1 : 0;
    }
  }
  EXPECT_EQ(wrong, 0) << what;
  EXPECT_GT(hits, 100) << what;
}

TEST(PathHitTest, StrokesAreHitWhereTheyAreDrawn) {
  Path corners;
  corners.moveTo({20, 90}).lineTo({45, 20}).lineTo({70, 95}).lineTo({100, 80}).cubicTo({130, 60}, {60, 20}, {100, 25});
  Path loop;
  loop.moveTo({30, 30}).lineTo({100, 35}).quadTo({110, 100}, {60, 90}).close();
  const std::vector<glm::mat3> transforms{
      glm::mat3{1.0F}, affine2D({70, -10}, 0.7F, {0.8F, 0.8F}), affine2D({125, 10}, 0.0F, {-0.9F, 1.1F})};  // turned, mirrored
  for (const Path* path : {&corners, &loop}) {
    for (const LineJoin join : {LineJoin::Miter, LineJoin::Round, LineJoin::Bevel}) {
      for (const LineCap cap : {LineCap::Butt, LineCap::Round, LineCap::Square}) {
        for (const glm::mat3& transform : transforms) {
          const std::string what = std::string{path == &loop ? "loop" : "corners"} + " join " + std::to_string(static_cast<int>(join)) +
                                   " cap " + std::to_string(static_cast<int>(cap));
          expectHitsWhatIsDrawn(*path, {.width = 12, .cap = cap, .join = join}, transform, what);
        }
      }
    }
  }
  // Tapered, without a corner: inside a sharp one drawing gives each side to the piece it lies
  // along, a hit counts for either, which differ by a few pixels where the widths do.
  Path bend;
  bend.moveTo({15, 100}).cubicTo({40, -20}, {80, 130}, {115, 30});
  expectHitsWhatIsDrawn(bend, {.cap = LineCap::Round, .widths = {{0.0F, 2.0F}, {0.5F, 20.0F}, {1.0F, 2.0F}}}, glm::mat3{1.0F},
                        "tapered");
}

TEST(PathHitTest, FillsCountByNonzeroWinding) {
  Path ring;
  ring.addCircle({50, 50}, 40);
  ring.moveTo({50, 30}).cubicTo({24, 30}, {24, 70}, {50, 70}).cubicTo({76, 70}, {76, 30}, {50, 30}).close();  // the other way round
  EXPECT_TRUE(hitsPath(ring, true, nullptr, {15, 50}));
  EXPECT_FALSE(hitsPath(ring, true, nullptr, {50, 50}));  // the hole
  EXPECT_FALSE(hitsPath(ring, true, nullptr, {20, 20}));  // within the circle's bounds, outside it
  EXPECT_FALSE(hitsPath(ring, false, nullptr, {15, 50}));
  Path twice;
  twice.addCircle({50, 50}, 40).addCircle({50, 50}, 20);
  EXPECT_TRUE(hitsPath(twice, true, nullptr, {50, 50}));  // the same way round: no hole
  // Against the circle's formula, over all of its bounds.
  Path circle;
  circle.addCircle({0, 0}, 10);
  for (float y = -11.0F; y <= 11.0F; y += 0.37F) {
    for (float x = -11.0F; x <= 11.0F; x += 0.37F) {
      const float distance = glm::length(glm::vec2{x, y});
      if (std::abs(distance - 10.0F) > 0.01F) {  // four cubics come this near to a circle
        EXPECT_EQ(hitsPath(circle, true, nullptr, {x, y}), distance < 10.0F) << x << ", " << y;
      }
    }
  }
  // Points level with a corner count once.
  Path diamond;
  diamond.moveTo({0, -10}).lineTo({10, 0}).lineTo({0, 10}).lineTo({-10, 0});  // open: closed for the fill
  EXPECT_TRUE(hitsPath(diamond, true, nullptr, {0, 0}));
  EXPECT_FALSE(hitsPath(diamond, true, nullptr, {-11, 0}));
  EXPECT_FALSE(hitsPath(diamond, true, nullptr, {-3, -10}));
  EXPECT_TRUE(hitsPath(diamond, true, nullptr, {-4, 5}));  // near the line that closes it
}

TEST(PathHitTest, DashGapsCountAndEmptyStrokesDoNot) {
  Path line;
  line.moveTo({0, 0}).lineTo({100, 0});
  const Stroke dashed{.width = 4, .dashes = {5, 20}};
  EXPECT_TRUE(hitsPath(line, false, &dashed, {15, 1}));
  const Stroke none{.width = 0};
  EXPECT_FALSE(hitsPath(line, false, &none, {15, 0}, 6));
  EXPECT_FALSE(hitsPath(Path{}, true, &dashed, {0, 0}, 6));
}

TEST(PathHitTest, ThinStrokesAreGrabbedInWindowPixels) {
  Path line;
  line.moveTo({0, 0}).lineTo({100, 0});
  const Stroke thin{.width = 1};
  EXPECT_FALSE(hitsPath(line, false, &thin, {50, 2.9F}));
  EXPECT_TRUE(hitsPath(line, false, &thin, {50, 2.9F}, 6));
  EXPECT_FALSE(hitsPath(line, false, &thin, {50, 3.1F}, 6));
  EXPECT_TRUE(hitsPath(line, false, &thin, {102.9F, 0}, 6));  // past the end as well
  // Drawn four times as large, three pixels are less than one of the path's units; stretched
  // across only, they stay three along the line.
  const glm::mat3 large = affine2D({0, 0}, 0.4F, {4, 4});
  EXPECT_TRUE(hitsPath(line, false, &thin, {50, 0.7F}, 6, large));
  EXPECT_FALSE(hitsPath(line, false, &thin, {50, 0.8F}, 6, large));
  const glm::mat3 small = affine2D({0, 0}, 0.4F, {0.25F, 0.25F});
  EXPECT_TRUE(hitsPath(line, false, &thin, {50, 11.9F}, 6, small));
  EXPECT_FALSE(hitsPath(line, false, &thin, {50, 12.1F}, 6, small));
  const glm::mat3 across = affine2D({0, 0}, 0.4F, {1, -4});
  EXPECT_FALSE(hitsPath(line, false, &thin, {50, 0.8F}, 6, across));
  EXPECT_TRUE(hitsPath(line, false, &thin, {102.9F, 0}, 6, across));
}

// --- Entities ---

class PathPickTest : public ::testing::Test {
 protected:
  void SetUp() override {
    registerSceneComponents(world);
    registerInteractionComponents(world);
    registerLayoutComponents(world);
    root = world.entity().set<Transform2D>({});
  }
  flecs::entity pickAt(glm::vec2 point) {
    updateWorldTransforms(root);
    return pick(root, point);
  }
  static Path diagonal() {
    Path path;
    path.moveTo({0, 0}).lineTo({100, 100});
    return path;
  }

  flecs::world world;
  flecs::entity root;
};

TEST_F(PathPickTest, AWireLeavesWhatItsBoundsCoverToOthers) {
  const flecs::entity box = spawn(root, Transform2D{.position = {80, 20}}, BoxVisual{.size = {20, 20}}, Interactive{});
  const flecs::entity wire = spawn(root, PathVisual{.path = diagonal(), .stroke = Stroke{.width = 2}}, Interactive{});
  EXPECT_EQ(pickAt({80, 20}), box);
  EXPECT_EQ(pickVisual(root, {80, 20}), box);
  EXPECT_EQ(pickAt({50, 53}), wire);  // 2.1 px off its middle
  EXPECT_EQ(pickVisual(root, {50, 53}), wire);
  EXPECT_FALSE(pickAt({50, 56}).is_valid());
  EXPECT_FALSE(pickVisual(root, {50, 56}).is_valid());
  // Its bounds are still what tools outline.
  EXPECT_EQ(visualArea(wire)->size, glm::vec2(102, 102));
}

TEST_F(PathPickTest, TurnedScaledAndMirroredPathsAreHitWhereTheyAreDrawn) {
  // Turned by -45 degrees the diagonal lies along x; its parent is twice as large, mirrored.
  const flecs::entity parent = spawn(root, Transform2D{.position = {400, 100}, .scale = {-2, 2}});
  const flecs::entity wire = spawn(parent, Transform2D{.rotation = -std::numbers::pi_v<float> / 4.0F},
                                   PathVisual{.path = diagonal(), .stroke = Stroke{.width = 1}}, Interactive{});
  EXPECT_EQ(pickAt({200, 100}), wire);
  EXPECT_EQ(pickAt({200, 102.8F}), wire);  // 3 window pixels, whatever the scale
  EXPECT_FALSE(pickAt({200, 103.2F}).is_valid());
  EXPECT_FALSE(pickAt({600, 100}).is_valid());  // where it would be without the mirror
  parent.set<Transform2D>({.position = {400, 100}, .scale = {0, 0}});
  EXPECT_FALSE(pickAt({400, 100}).is_valid());
}

TEST_F(PathPickTest, ABoxOrALayoutCountsInsteadOfThePath) {
  const flecs::entity arrow = spawn(root, PathVisual{.path = diagonal(), .fill = glm::vec4{1}}, Interactive{});
  EXPECT_FALSE(pickAt({30, 80}).is_valid());
  arrow.set<LayoutRect>({.size = {100, 100}});
  EXPECT_EQ(pickAt({30, 80}), arrow);
  arrow.remove<LayoutRect>().set<BoxVisual>({.size = {10, 10}, .pivot = {0, 0}});
  EXPECT_EQ(pickAt({5, 9}), arrow);
  EXPECT_FALSE(pickAt({50, 50}).is_valid());
}

TEST_F(PathPickTest, ARopeAndAChainAreAsWideAsTheirImages) {
  const flecs::entity rope = spawn(root, PathVisual{.path = diagonal()}, PathImageVisual{.width = 20}, Interactive{});
  EXPECT_EQ(pickAt({56, 44}), rope);  // 8.5 off the path
  EXPECT_FALSE(pickAt({60, 44}).is_valid());
  rope.remove<PathImageVisual>();
  EXPECT_FALSE(pickAt({50, 50}).is_valid());  // draws nothing now
  rope.set<ChainVisual>({.size = {30, 12}});
  EXPECT_EQ(pickAt({54, 46}), rope);
  EXPECT_FALSE(pickAt({56, 44}).is_valid());
}

TEST_F(PathPickTest, AWireThroughOtherEntitiesTakesThePointerWhereItRuns) {
  const flecs::entity from = spawn(root, Transform2D{.position = {10, 10}});
  const flecs::entity to = spawn(root, Transform2D{.position = {110, 10}});
  const flecs::entity wire = spawn(root, Interactive{}, Transform2D{.position = {50, 50}, .rotation = 0.6F},
                                   PathThrough{.points = {from, to}, .build = [](std::span<const glm::vec2> points) {
                                                 Path path;
                                                 path.moveTo(points[0]).lineTo(points[1]);
                                                 return PathVisual{.path = path, .stroke = Stroke{.width = 2}};
                                               }});
  updateWorldTransforms(root);
  updatePathsThrough(world);
  EXPECT_EQ(pickAt({60, 12}), wire);
  to.set<Transform2D>({.position = {10, 110}});
  updateWorldTransforms(root);
  updatePathsThrough(world);
  EXPECT_FALSE(pickAt({60, 12}).is_valid());
  EXPECT_EQ(pickAt({12, 60}), wire);
}

TEST_F(PathPickTest, AConfinedDragKeepsThePathInside) {
  const flecs::entity frame = spawn(root, Transform2D{}, LayoutRect{.size = {200, 200}});
  Path square;
  square.addRoundedRect({0, 0}, {40, 40}, 0);
  const flecs::entity shape = spawn(frame, Transform2D{.position = {50, 50}}, PathVisual{.path = square, .fill = glm::vec4{1}},
                                    Draggable{.confine = true});
  PointerInteraction interaction;
  const auto at = [&](glm::vec2 position, bool down) {
    updateWorldTransforms(root);
    interaction.update(root, PointerState{.position = position, .primaryDown = down, .inside = true});
  };
  at({60, 60}, true);
  at({500, 60}, true);
  EXPECT_EQ(shape.get<Transform2D>().position, glm::vec2(160, 50));
  at({500, 60}, false);
}

}  // namespace
