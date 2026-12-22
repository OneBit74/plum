// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <vector>

#include "plum/render/damage.hpp"
#include "plum/render/draw_list.hpp"

namespace {

using plum::Box;
using plum::ClipRect;
using plum::computeDamage;
using plum::Damage;
using plum::DrawList;
using plum::QuadFootprint;

const glm::vec2 kViewport{800, 600};

std::vector<QuadFootprint> frame(const std::vector<Box>& boxes) {
  DrawList list;
  for (const Box& b : boxes) {
    list.addBox(b);
  }
  list.build();
  return {list.footprints().begin(), list.footprints().end()};
}

Box box(glm::vec2 center, glm::vec2 size, glm::vec4 color = {1, 1, 1, 1}, float z = 0) {
  return {.center = center, .size = size, .color = color, .z = z};
}

TEST(DamageTest, NothingChangedNothingToDraw) {
  const auto a = frame({box({100, 100}, {50, 50}), box({300, 300}, {20, 20})});
  const Damage d = computeDamage(a, a, kViewport);
  EXPECT_FALSE(d.full);
  EXPECT_TRUE(d.rects.empty());
}

TEST(DamageTest, AChangedQuadDamagesItsOldAndNewPlace) {
  const auto a = frame({box({100, 100}, {50, 50}), box({400, 300}, {20, 20})});
  const auto b = frame({box({110, 100}, {50, 50}), box({400, 300}, {20, 20})});
  const Damage d = computeDamage(a, b, kViewport, 0.0F);
  // Old 75..125, new 85..135 (plus the box's one-pixel antialiasing margin): they overlap,
  // so one area.
  ASSERT_EQ(d.rects.size(), 1U);
  EXPECT_FLOAT_EQ(d.rects[0].min.x, 74.0F);
  EXPECT_FLOAT_EQ(d.rects[0].max.x, 136.0F);
  EXPECT_FLOAT_EQ(d.rects[0].min.y, 74.0F);
  EXPECT_FLOAT_EQ(d.rects[0].max.y, 126.0F);
}

TEST(DamageTest, AColorChangeOrARemovalDamagesTheQuad) {
  const auto a = frame({box({100, 100}, {50, 50})});
  const auto b = frame({box({100, 100}, {50, 50}, {1, 0, 0, 1})});
  EXPECT_TRUE(computeDamage(a, b, kViewport).rects.size() > 0U);
  EXPECT_TRUE(computeDamage(a, frame({}), kViewport).rects.size() > 0U);
  EXPECT_TRUE(computeDamage(frame({}), a, kViewport).rects.size() > 0U);
}

TEST(DamageTest, ChangesCoveredByAnUnchangedOpaqueQuadOnTopDoNotCount) {
  const Box window = box({200, 200}, {200, 200}, {0.2F, 0.2F, 0.2F, 1}, 10);  // drawn last (z)
  const auto a = frame({box({200, 200}, {20, 20}), window});
  const auto b = frame({box({205, 200}, {20, 20}), window});  // behind the window
  EXPECT_FALSE(computeDamage(a, b, kViewport).rects.size() > 0U);
  // A translucent window does not hide it, nor one drawn before it.
  const Box glass = box({200, 200}, {200, 200}, {0.2F, 0.2F, 0.2F, 0.5F}, 10);
  EXPECT_TRUE(computeDamage(frame({box({200, 200}, {20, 20}), glass}), frame({box({205, 200}, {20, 20}), glass}),
                            kViewport).rects.size() > 0U);
  const Box under = box({200, 200}, {200, 200}, {0.2F, 0.2F, 0.2F, 1}, -10);
  EXPECT_TRUE(computeDamage(frame({box({200, 200}, {20, 20}), under}), frame({box({205, 200}, {20, 20}), under}),
                            kViewport).rects.size() > 0U);
  // Sticking out of the window: it counts.
  EXPECT_TRUE(computeDamage(a, frame({box({300, 200}, {20, 20}), window}), kViewport).rects.size() > 0U);
}

TEST(DamageTest, RoundedCornersAndBlurDoNotHide) {
  Box rounded = box({200, 200}, {200, 200}, {0.2F, 0.2F, 0.2F, 1}, 10);
  rounded.cornerRadii = glm::vec4{40};
  // Near the corner: inside the box but not inside its opaque core.
  const auto a = frame({box({112, 112}, {8, 8}), rounded});
  const auto b = frame({box({114, 112}, {8, 8}), rounded});
  EXPECT_TRUE(computeDamage(a, b, kViewport).rects.size() > 0U);
  Box shadow = box({200, 200}, {200, 200}, {0, 0, 0, 1}, 10);
  shadow.blur = 8;
  EXPECT_TRUE(computeDamage(frame({box({200, 200}, {20, 20}), shadow}), frame({box({205, 200}, {20, 20}), shadow}),
                            kViewport).rects.size() > 0U);
}

TEST(DamageTest, FarApartChangesStaySeparateAndNearOnesMerge) {
  const auto a = frame({box({50, 50}, {10, 10}), box({700, 500}, {10, 10}), box({60, 50}, {10, 10})});
  const auto b = frame({box({50, 52}, {10, 10}), box({700, 502}, {10, 10}), box({60, 52}, {10, 10})});
  const Damage d = computeDamage(a, b, kViewport);
  ASSERT_EQ(d.rects.size(), 2U);  // the two near the top left touch: one area
  for (std::size_t i = 0; i < d.rects.size(); ++i) {
    for (std::size_t j = i + 1; j < d.rects.size(); ++j) {
      EXPECT_TRUE(plum::intersect(d.rects[i], d.rects[j]).empty());  // disjoint
    }
  }
}

TEST(DamageTest, ManyChangesBecomeAFewAreas) {
  std::vector<Box> before;
  std::vector<Box> after;
  for (int i = 0; i < 100; ++i) {
    const glm::vec2 at{20.0F + static_cast<float>((i % 10) * 75), 20.0F + static_cast<float>((i / 10) * 55)};
    before.push_back(box(at, {4, 4}));
    after.push_back(box(at, {5, 5}));
  }
  const Damage d = computeDamage(frame(before), frame(after), kViewport, 1.0F, 1.0F, 8);
  EXPECT_FALSE(d.full);
  EXPECT_LE(d.rects.size(), 8U);
  EXPECT_FALSE(d.rects.empty());
}

TEST(DamageTest, LargeChangesRedrawEverything) {
  const auto a = frame({box({400, 300}, {700, 500})});
  const auto b = frame({box({400, 300}, {700, 500}, {1, 0, 0, 1})});
  EXPECT_TRUE(computeDamage(a, b, kViewport).full);
}

TEST(DamageTest, ClippedQuadsDamageOnlyInsideTheirClip) {
  Box inside = box({100, 100}, {100, 100});
  inside.clip = ClipRect{{90, 90}, {110, 110}};
  Box moved = inside;
  moved.center.x = 104;
  const Damage d = computeDamage(frame({inside}), frame({moved}), kViewport, 0.0F);
  ASSERT_TRUE(d.rects.size() > 0U);
  EXPECT_EQ(d.rects.front(), (ClipRect{{90, 90}, {110, 110}}));
}

}  // namespace
