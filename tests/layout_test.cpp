#include <gtest/gtest.h>

#include <memory>
#include <numbers>

#include "engine/ecs/components.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/text/text_layout.hpp"
#include "mocks.hpp"

namespace {

using engine::LayoutAlign;
using engine::LayoutContainer;
using engine::LayoutDirection;
using engine::LayoutItem;
using engine::LayoutJustify;
using engine::SizeRule;
using engine::Transform2D;
using ::testing::_;
using ::testing::NiceMock;

const std::filesystem::path kFonts = ENGINE_TEST_ASSETS_DIR "/fonts";

class LayoutTest : public ::testing::Test {
 protected:
  void SetUp() override {
    engine::registerSceneComponents(world);
    engine::registerLayoutComponents(world);
    const std::u32string text = U"OK Cancel Hello";
    font = std::make_shared<engine::SlugFont>(engine::FontFace{kFonts / "Inter-Regular.ttf"}, text);
    ON_CALL(renderer, font(_)).WillByDefault([this](engine::FontId) { return font; });
  }

  flecs::entity container(flecs::entity parent, LayoutContainer layout,
                          LayoutItem item = {}) {
    flecs::entity e = world.entity().set<Transform2D>({}).set<LayoutContainer>(layout);
    if (parent.is_valid()) {
      e.child_of(parent).set<LayoutItem>(item);
    }
    return e;
  }

  flecs::entity item(flecs::entity parent, LayoutItem rules) {
    return world.entity().child_of(parent).set<Transform2D>({}).set<LayoutItem>(rules);
  }

  flecs::entity fixed(flecs::entity parent, float w, float h) {
    return item(parent, {SizeRule::fixed(w), SizeRule::fixed(h)});
  }

  void layout(flecs::entity root, glm::vec2 available) {
    engine::updateLayout(root, available, renderer);
  }

  static glm::vec2 position(flecs::entity e) { return e.get<Transform2D>().position; }
  static glm::vec2 size(flecs::entity e) { return e.get<engine::LayoutRect>().size; }

  flecs::world world;
  NiceMock<engine::testing_support::MockRenderer> renderer;
  std::shared_ptr<engine::SlugFont> font;
};

TEST_F(LayoutTest, RowPlacesItemsWithPaddingAndGap) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row,
                                           .padding = {10, 5, 10, 5}, .gap = 4});
  const flecs::entity a = fixed(row, 30, 20);
  const flecs::entity b = fixed(row, 50, 10);
  layout(row, {400, 100});

  EXPECT_EQ(position(a), glm::vec2(10, 5));
  EXPECT_EQ(position(b), glm::vec2(44, 5));  // 10 + 30 + 4
  EXPECT_EQ(size(b), glm::vec2(50, 10));
  EXPECT_EQ(size(row), glm::vec2(400, 100));  // a root without LayoutItem takes `available`
}

TEST_F(LayoutTest, FitContainersWrapTheirChildren) {
  const flecs::entity column = container({}, {.direction = LayoutDirection::Column,
                                              .padding = {8, 8, 8, 8}, .gap = 2});
  column.set<LayoutItem>({});  // fit both ways
  fixed(column, 30, 20);
  fixed(column, 50, 10);
  layout(column, {400, 400});

  EXPECT_EQ(size(column), glm::vec2(8 + 50 + 8, 8 + 20 + 2 + 10 + 8));
}

TEST_F(LayoutTest, GrowItemsShareTheLeftoverSpaceByWeight) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .gap = 10});
  const flecs::entity fixedItem = fixed(row, 40, 10);
  const flecs::entity one = item(row, {SizeRule::grow(1), SizeRule::fixed(10)});
  const flecs::entity three = item(row, {SizeRule::grow(3), SizeRule::fixed(10)});
  layout(row, {240, 50});

  // 240 - 40 - 2 * 10 gap = 180 leftover: 45 and 135.
  EXPECT_EQ(size(one).x, 45.0F);
  EXPECT_EQ(size(three).x, 135.0F);
  EXPECT_EQ(position(one).x, 50.0F);
  EXPECT_EQ(position(three).x, 105.0F);
  EXPECT_EQ(position(fixedItem).x, 0.0F);
}

TEST_F(LayoutTest, AlignPlacesItemsAcrossTheDirection) {
  for (const auto& [align, y, height] :
       {std::tuple{LayoutAlign::Start, 0.0F, 20.0F}, std::tuple{LayoutAlign::Center, 40.0F, 20.0F},
        std::tuple{LayoutAlign::End, 80.0F, 20.0F}, std::tuple{LayoutAlign::Stretch, 0.0F, 100.0F}}) {
    const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .align = align});
    const flecs::entity a = fixed(row, 30, 20);
    layout(row, {200, 100});
    EXPECT_EQ(position(a).y, y) << static_cast<int>(align);
    EXPECT_EQ(size(a).y, height) << static_cast<int>(align);
  }
}

TEST_F(LayoutTest, JustifyDistributesItemsWhenNothingGrows) {
  for (const auto& [justify, firstX, secondX] :
       {std::tuple{LayoutJustify::Start, 0.0F, 30.0F}, std::tuple{LayoutJustify::Center, 70.0F, 100.0F},
        std::tuple{LayoutJustify::End, 140.0F, 170.0F},
        std::tuple{LayoutJustify::SpaceBetween, 0.0F, 170.0F}}) {
    const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .justify = justify});
    const flecs::entity a = fixed(row, 30, 10);
    const flecs::entity b = fixed(row, 30, 10);
    layout(row, {200, 10});
    EXPECT_EQ(position(a).x, firstX) << static_cast<int>(justify);
    EXPECT_EQ(position(b).x, secondX) << static_cast<int>(justify);
  }
}

TEST_F(LayoutTest, TextItemsAreSizedByTheirMeasuredText) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .padding = {6, 4, 6, 4}});
  row.set<LayoutItem>({});
  const flecs::entity label = item(row, {}).set<engine::TextVisual>({.text = "Cancel", .size = 20});
  layout(row, {500, 500});

  const engine::TextMetrics m = engine::measureText(font->data(), U"Cancel", 20);
  EXPECT_FLOAT_EQ(size(label).x, m.width);
  EXPECT_FLOAT_EQ(size(label).y, m.height);
  EXPECT_FLOAT_EQ(size(row).x, m.width + 12);
}

TEST_F(LayoutTest, MeasuresCharactersTheFontHasNotBuiltYet) {
  ASSERT_EQ(font->data().find(U'\u00F1'), nullptr);  // "ñ" is not in the initial set
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({});
  const flecs::entity label = item(row, {}).set<engine::TextVisual>({.text = "Se\xC3\xB1or", .size = 20});
  layout(row, {500, 500});
  ASSERT_NE(font->data().find(U'\u00F1'), nullptr);  // built on demand
  EXPECT_NE(font->data().find(U'\u00F1'), font->data().find(U'\0'));  // a real glyph
  EXPECT_FLOAT_EQ(size(label).x, engine::measureText(font->data(), U"Se\u00F1or", 20).width);
}

TEST_F(LayoutTest, ImagesFitToTheirSize) {
  const flecs::entity column = container({}, {});
  column.set<LayoutItem>({});
  item(column, {}).set<engine::ImageVisual>({.size = {24, 16}});
  layout(column, {500, 500});
  EXPECT_EQ(size(column), glm::vec2(24, 16));
}

TEST_F(LayoutTest, NestedContainersAreLaidOutInsideTheirSlot) {
  const flecs::entity column = container({}, {.direction = LayoutDirection::Column, .gap = 5});
  fixed(column, 100, 30);
  const flecs::entity row = container(column, {.direction = LayoutDirection::Row, .gap = 2},
                                      {SizeRule::grow(), SizeRule::fit()});
  fixed(row, 20, 20);
  const flecs::entity spacer = item(row, {SizeRule::grow(), SizeRule::fixed(1)});
  const flecs::entity last = fixed(row, 20, 20);
  layout(column, {300, 200});

  EXPECT_EQ(position(row), glm::vec2(0, 35));
  EXPECT_EQ(size(row), glm::vec2(300, 20));  // grow across a column: full width
  EXPECT_EQ(size(spacer).x, 300.0F - 40.0F - 4.0F);
  EXPECT_EQ(position(last).x, 280.0F);  // relative to the row
}

TEST_F(LayoutTest, PositionsAreWholePixels) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row,
                                           .align = LayoutAlign::Center,
                                           .justify = LayoutJustify::Center});
  const flecs::entity a = fixed(row, 33, 11);
  layout(row, {100, 50});
  EXPECT_EQ(position(a), glm::vec2(34, 20));  // 33.5 and 19.5 rounded
}

TEST_F(LayoutTest, KeepsRotationAndScaleOfItems) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .gap = 10});
  fixed(row, 30, 10);
  const flecs::entity tilted = fixed(row, 30, 10);
  tilted.set<Transform2D>({.rotation = 0.5F, .scale = {2.0F, 2.0F}});
  layout(row, {200, 50});
  EXPECT_EQ(position(tilted), glm::vec2(40, 0));
  EXPECT_FLOAT_EQ(tilted.get<Transform2D>().rotation, 0.5F);
  EXPECT_EQ(tilted.get<Transform2D>().scale, glm::vec2(2.0F));
}

TEST_F(LayoutTest, HiddenItemsTakeNoSpace) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  fixed(row, 30, 10).add<engine::Hidden>();
  const flecs::entity b = fixed(row, 30, 10);
  layout(row, {200, 50});
  EXPECT_EQ(position(b).x, 0.0F);
}

TEST_F(LayoutTest, LaidOutVisualsFillTheirRectFromTheTopLeft) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .padding = {10, 10, 0, 0}});
  item(row, {SizeRule::fixed(80), SizeRule::fixed(30)})
      .set<engine::BoxVisual>({.size = {5, 5}, .pivot = {0.5F, 0.5F}})  // ignored when laid out
      .set<engine::TextVisual>({.text = "OK", .size = 20});
  engine::Box box;
  engine::Text text;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const engine::Box& b) { box = b; });
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const engine::Text& t) { text = t; });
  layout(row, {200, 100});
  engine::renderScene(row, renderer);

  EXPECT_EQ(box.size, glm::vec2(80, 30));
  EXPECT_EQ(box.center, glm::vec2(40, 15));
  const glm::vec2 corner{box.transform * glm::vec3{box.center - (box.size * 0.5F), 1.0F}};
  EXPECT_EQ(corner, glm::vec2(10, 10));
  EXPECT_FLOAT_EQ(text.position.y, font->metrics().ascender * 20.0F);  // first baseline
}

TEST_F(LayoutTest, LaidOutInteractiveItemsAreHitOnTheirRect) {
  engine::registerInteractionComponents(world);
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .gap = 10});
  fixed(row, 30, 20);
  const flecs::entity button = fixed(row, 50, 20).add<engine::Interactive>();
  layout(row, {200, 50});
  engine::updateWorldTransforms(row);
  EXPECT_EQ(engine::pick(row, {45, 10}), button);
  EXPECT_FALSE(engine::pick(row, {35, 10}).is_valid());  // in the gap
}

}  // namespace

namespace {

class HiDpiLayoutTest : public ::testing::Test {
 protected:
  void SetUp() override {
    engine::registerSceneComponents(world);
    engine::registerLayoutComponents(world);
  }
  flecs::world world;
  NiceMock<engine::testing_support::MockRenderer> renderer;
};

// Positions are rounded to physical pixels: at a content scale of 1.5 a logical position
// is a multiple of 1 / 1.5, not a whole number.
TEST_F(HiDpiLayoutTest, RoundsToPhysicalPixels) {
  ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(1.5F));
  const flecs::entity row = world.entity().set<Transform2D>({}).set<LayoutContainer>(
      {.direction = LayoutDirection::Row, .align = LayoutAlign::Center, .justify = LayoutJustify::Center});
  const flecs::entity a = world.entity().child_of(row).set<Transform2D>({})
      .set<LayoutItem>({SizeRule::fixed(33), SizeRule::fixed(11)});
  engine::updateLayout(row, {100, 50}, renderer);
  // 33.5 * 1.5 = 50.25 -> 50 physical -> 33.333 logical; 19.5 * 1.5 = 29.25 -> 29 -> 19.333.
  const glm::vec2 p = a.get<Transform2D>().position;
  EXPECT_NEAR(p.x, 50.0F / 1.5F, 1e-4F);
  EXPECT_NEAR(p.y, 29.0F / 1.5F, 1e-4F);
}

TEST_F(HiDpiLayoutTest, ZeroScaleFromAMockMeansOne) {
  ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(0.0F));
  const flecs::entity row = world.entity().set<Transform2D>({}).set<LayoutContainer>(
      {.direction = LayoutDirection::Row, .justify = LayoutJustify::Center});
  const flecs::entity a = world.entity().child_of(row).set<Transform2D>({})
      .set<LayoutItem>({SizeRule::fixed(33), SizeRule::fixed(11)});
  engine::updateLayout(row, {100, 50}, renderer);
  EXPECT_EQ(a.get<Transform2D>().position.x, 34.0F);
}

}  // namespace
