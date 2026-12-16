#include <gtest/gtest.h>

#include <memory>
#include <numbers>

#include "engine/ecs/components.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "engine/text/utf8.hpp"
#include "engine/text/text_editor.hpp"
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

// --- What takes part in a layout ---

TEST_F(LayoutTest, VisualsAndLayoutComponentsBringATransform) {
  const flecs::entity box = world.entity().set<engine::BoxVisual>({});
  const flecs::entity text = world.entity().set<engine::TextVisual>({});
  const flecs::entity item = world.entity().set<LayoutItem>({});
  const flecs::entity row = world.entity().set<LayoutContainer>({});
  for (const flecs::entity e : {box, text, item, row}) {
    EXPECT_TRUE(e.has<Transform2D>());
    EXPECT_TRUE(e.has(flecs::OrderedChildren));  // Transform2D's own trait comes along too
  }
}

TEST_F(LayoutTest, ChildrenAreItemsUnlessFloatingOrWithoutATransform) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .gap = 10});
  const flecs::entity a = world.entity().child_of(row).set<engine::TextVisual>({.text = "OK", .size = 20});
  const flecs::entity free = world.entity().child_of(row).set<Transform2D>({.position = {7, 8}}).add<engine::Floating>();
  const flecs::entity b = fixed(row, 30, 10);
  const flecs::entity plain = world.entity().child_of(row);  // no transform: not drawn, not laid out
  layout(row, {500, 100});
  EXPECT_TRUE(a.has<engine::LayoutRect>());
  EXPECT_NEAR(position(b).x, size(a).x + 10.0F, 0.5F);  // the floating child took no space (positions snap to pixels)
  EXPECT_EQ(position(free), glm::vec2(7, 8));
  EXPECT_FALSE(free.has<engine::LayoutRect>());
  EXPECT_FALSE(plain.has<engine::LayoutRect>());
  EXPECT_TRUE(engine::isLayoutItem(a));
  EXPECT_FALSE(engine::isLayoutItem(free));
  EXPECT_FALSE(engine::isLayoutItem(plain));
  EXPECT_EQ(engine::layoutItemOf(a).width.kind, SizeRule::Kind::Fit);  // the default rules

  // Becoming Floating later drops the rect layout gave it.
  a.add<engine::Floating>();
  EXPECT_FALSE(a.has<engine::LayoutRect>());
  layout(row, {500, 100});
  EXPECT_EQ(position(b).x, 0.0F);
}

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
    // Fit height (at least 20): Stretch fills it.
    const flecs::entity a = item(row, {.width = SizeRule::fixed(30), .height = SizeRule::fit(), .minSize = {-1, 20}});
    layout(row, {200, 100});
    EXPECT_EQ(position(a).y, y) << static_cast<int>(align);
    EXPECT_EQ(size(a).y, height) << static_cast<int>(align);
  }
  // A fixed size across is kept under Stretch, like a definite size in CSS.
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .align = LayoutAlign::Stretch});
  const flecs::entity fixedItem = fixed(row, 30, 20);
  layout(row, {200, 100});
  EXPECT_EQ(size(fixedItem).y, 20.0F);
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

  const engine::TextMetrics m = engine::measureText(*font, "Cancel", 20);
  EXPECT_FLOAT_EQ(size(label).x, m.width);
  EXPECT_FLOAT_EQ(size(label).y, m.height);
  EXPECT_FLOAT_EQ(size(row).x, m.width + 12);
}

TEST_F(LayoutTest, TextIsMeasuredWithItsFeatures) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({});
  const flecs::entity plain = item(row, {}).set<engine::TextVisual>({.text = "111", .size = 20});
  const flecs::entity tabular =
      item(row, {}).set<engine::TextVisual>({.text = "111", .size = 20, .features = "tnum"});
  layout(row, {500, 500});
  EXPECT_FLOAT_EQ(size(tabular).x, engine::measureText(*font, "111", 20, "tnum").width);
  EXPECT_GT(size(tabular).x, size(plain).x);  // tabular ones are wider than proportional ones
}

TEST_F(LayoutTest, MeasuresCharactersTheFontHasNotBuiltYet) {
  const std::uint32_t enye = engine::FontFace{kFonts / "Inter-Regular.ttf"}.glyphIndex(U'\u00F1');
  ASSERT_NE(enye, 0U);
  ASSERT_EQ(font->data().findGlyph(enye), nullptr);  // "ñ" is not in the initial set
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({});
  const flecs::entity label = item(row, {}).set<engine::TextVisual>({.text = "Se\xC3\xB1" "or", .size = 20});
  layout(row, {500, 500});
  EXPECT_NE(font->data().findGlyph(enye), nullptr);  // built on demand by shaping
  EXPECT_FLOAT_EQ(size(label).x, engine::measureText(*font, "Se\xC3\xB1" "or", 20).width);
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

// --- Text alignment and wrapping ---

TEST_F(LayoutTest, WrappingTextTakesTheHeightOfItsLinesAndPushesTheContainer) {
  const flecs::entity column = container({}, {.direction = LayoutDirection::Column,
                                              .align = engine::LayoutAlign::Stretch});
  column.set<LayoutItem>({SizeRule::fixed(120), SizeRule::fit()});
  const flecs::entity label = item(column, {}).set<engine::TextVisual>(
      {.text = "Hello Cancel Hello Cancel Hello", .size = 20, .wrap = true});
  const flecs::entity below = fixed(column, 50, 10);
  layout(column, {800, 600});
  const float lineHeight = engine::measureText(*font, "Hello", 20).lineHeight;
  const auto lines = engine::wrapLines(*font, "Hello Cancel Hello Cancel Hello", 20, 120);
  ASSERT_GT(lines.size(), 1U);
  EXPECT_FLOAT_EQ(size(label).x, 120.0F);
  EXPECT_FLOAT_EQ(size(label).y, static_cast<float>(lines.size()) * lineHeight);
  EXPECT_NEAR(position(below).y, size(label).y, 0.5F);  // moved down by the second pass (whole pixels)
  EXPECT_FLOAT_EQ(size(column).y, size(label).y + 10.0F);
  // It can shrink to its widest word, not further.
  EXPECT_FLOAT_EQ(label.get<engine::LayoutRect>().contentMin.x,
                  engine::measureText(*font, "Cancel", 20).width);
}

TEST_F(LayoutTest, WrappingTextInAWideRowStaysOnOneLine) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  const flecs::entity label = item(row, {}).set<engine::TextVisual>({.text = "Hello Cancel", .size = 20, .wrap = true});
  layout(row, {800, 600});
  const engine::TextMetrics m = engine::measureText(*font, "Hello Cancel", 20);
  EXPECT_FLOAT_EQ(size(label).x, m.width);
  EXPECT_FLOAT_EQ(size(label).y, m.height);
}

TEST_F(LayoutTest, AlignedTextIsPlacedInsideItsRect) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  const flecs::entity centered = item(row, {SizeRule::fixed(200), SizeRule::fit()})
      .set<engine::TextVisual>({.text = "OK", .size = 20, .align = engine::TextAlign::Center});
  std::vector<engine::Text> texts;
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const engine::Text& t) { texts.push_back(t); });
  layout(row, {800, 600});
  engine::renderScene(row, renderer);
  ASSERT_EQ(texts.size(), 1U);
  const float width = engine::measureText(*font, "OK", 20).width;
  EXPECT_FLOAT_EQ(texts[0].position.x, (200.0F - width) * 0.5F);

  texts.clear();
  centered.ensure<engine::TextVisual>().align = engine::TextAlign::End;
  engine::renderScene(row, renderer);
  EXPECT_FLOAT_EQ(texts[0].position.x, 200.0F - width);
}

TEST_F(LayoutTest, WrappedLinesAreDrawnOneBelowTheOther) {
  const flecs::entity column = container({}, {.direction = LayoutDirection::Column,
                                              .align = engine::LayoutAlign::Stretch});
  column.set<LayoutItem>({SizeRule::fixed(120), SizeRule::fit()});
  item(column, {}).set<engine::TextVisual>(
      {.text = "Hello Cancel Hello", .size = 20, .align = engine::TextAlign::Right, .wrap = true});
  std::vector<engine::Text> texts;
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const engine::Text& t) { texts.push_back(t); });
  layout(column, {800, 600});
  engine::renderScene(column, renderer);
  ASSERT_GE(texts.size(), 2U);
  const float lineHeight = engine::measureText(*font, "Hello", 20).lineHeight;
  EXPECT_FLOAT_EQ(texts[1].position.y - texts[0].position.y, lineHeight);
  // Right aligned, trailing spaces not counted: each line ends at the right edge.
  const std::string_view first = texts[0].utf8;
  EXPECT_NEAR(texts[0].position.x + engine::measureText(*font, first.substr(0, first.find_last_not_of(' ') + 1), 20).width,
              120.0F, 1e-3F);
}

TEST_F(LayoutTest, TextScrolledOutOfViewIsNotShapedOrDrawn) {
  engine::registerScrollComponents(world);
  const flecs::entity list = container({}, {.direction = LayoutDirection::Column});
  list.set<LayoutItem>({SizeRule::fixed(200), SizeRule::fixed(100)}).set<engine::ScrollContainer>({});
  for (int i = 0; i < 20; ++i) {
    item(list, {}).set<engine::TextVisual>({.text = "Hello " + std::to_string(i), .size = 20});
  }
  std::vector<std::string> drawn;
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const engine::Text& t) { drawn.emplace_back(t.utf8); });
  layout(list, {800, 600});
  engine::renderScene(list, renderer);
  // About 100 px of 24 px lines are visible, plus labels within an em of the edge.
  ASSERT_GE(drawn.size(), 5U);
  EXPECT_LE(drawn.size(), 6U);
  EXPECT_EQ(drawn.front(), "Hello 0");

  drawn.clear();
  list.ensure<engine::ScrollContainer>().offset.y = 240;  // ten lines down
  layout(list, {800, 600});
  engine::renderScene(list, renderer);
  ASSERT_FALSE(drawn.empty());
  EXPECT_LE(drawn.size(), 7U);
  for (const std::string& text : drawn) {
    const int index = std::stoi(text.substr(6));
    EXPECT_GE(index, 8) << text;
    EXPECT_LE(index, 15) << text;
  }
}

TEST_F(LayoutTest, StartAlignsRightToLeftTextRight) {
  font->setFallbacks({std::make_shared<engine::SlugFont>(engine::FontFace{kFonts / "NotoSansHebrew-Regular.ttf"})});
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  item(row, {SizeRule::fixed(200), SizeRule::fit()}).set<engine::TextVisual>(
      {.text = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", .size = 20});  // shalom; align Start
  std::vector<engine::Text> texts;
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const engine::Text& t) { texts.push_back(t); });
  layout(row, {800, 600});
  engine::renderScene(row, renderer);
  ASSERT_EQ(texts.size(), 1U);
  EXPECT_NEAR(texts[0].position.x + (font->shape(texts[0].utf8)->width * 20.0F), 200.0F, 1e-3F);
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

// --- Shrinking, min and max sizes ---

TEST_F(LayoutTest, ShrinksItemsInProportionToTheirSize) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({SizeRule::fixed(200), SizeRule::fixed(50)});
  // Fixed sizes shrink only when given a minimum.
  const flecs::entity a = item(row, {.width = SizeRule::fixed(200), .height = SizeRule::fixed(10), .minSize = {0, -1}});
  const flecs::entity b = item(row, {.width = SizeRule::fixed(100), .height = SizeRule::fixed(10), .minSize = {0, -1}});
  layout(row, {800, 600});
  // 100 px missing, taken 2:1 (by size).
  EXPECT_NEAR(size(a).x, 200.0F - (100.0F * 2.0F / 3.0F), 0.01F);
  EXPECT_NEAR(size(b).x, 100.0F - (100.0F / 3.0F), 0.01F);
  EXPECT_NEAR(position(b).x, 133.0F, 0.01F);  // whole pixels
}

TEST_F(LayoutTest, ShrinkingStopsAtTheMinimumAndTheOthersGiveMore) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({SizeRule::fixed(200), SizeRule::fixed(50)});
  const flecs::entity a = item(row, {.width = SizeRule::fixed(150), .height = SizeRule::fixed(10), .minSize = {120, -1}});
  const flecs::entity b = item(row, {.width = SizeRule::fixed(150), .height = SizeRule::fixed(10), .minSize = {0, -1}});
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(a).x, 120.0F);
  EXPECT_FLOAT_EQ(size(b).x, 80.0F);
}

TEST_F(LayoutTest, FixedSizesGrowWhenTheirContentNeedsMore) {
  // A 100 px wide row whose label needs more: the row widens to the label (the content
  // minimum), as a CSS box with min-width: auto would. Later, shorter text: back to 100.
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .padding = {5, 0, 5, 0}});
  row.set<LayoutItem>({SizeRule::fixed(100), SizeRule::fit()});
  const flecs::entity label = item(row, {}).set<engine::TextVisual>({.text = "Hello Cancel Hello", .size = 20});
  layout(row, {800, 600});
  const float text = engine::measureText(*font, "Hello Cancel Hello", 20).width;
  ASSERT_GT(text + 10.0F, 100.0F);
  EXPECT_FLOAT_EQ(size(row).x, text + 10.0F);
  label.ensure<engine::TextVisual>().text = "OK";
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(row).x, 100.0F);
  // With an explicit minimum the fixed size is kept (the content overflows).
  row.set<LayoutItem>({.width = SizeRule::fixed(100), .height = SizeRule::fit(), .minSize = {50, -1}});
  label.ensure<engine::TextVisual>().text = "Hello Cancel Hello";
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(row).x, 100.0F);
}

TEST_F(LayoutTest, ShrinkZeroKeepsTheSize) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({SizeRule::fixed(200), SizeRule::fixed(50)});
  const flecs::entity a = item(row, {.width = SizeRule::fixed(150), .height = SizeRule::fixed(10), .minSize = {0, -1}, .shrink = 0});
  const flecs::entity b = item(row, {.width = SizeRule::fixed(150), .height = SizeRule::fixed(10), .minSize = {0, -1}});
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(a).x, 150.0F);
  EXPECT_FLOAT_EQ(size(b).x, 50.0F);
}

TEST_F(LayoutTest, FixedSizesAndTextDoNotShrinkByDefault) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({SizeRule::fixed(60), SizeRule::fixed(50)});
  const flecs::entity a = fixed(row, 50, 10);
  const flecs::entity text = item(row, {}).set<engine::TextVisual>({.text = "Hello", .size = 20});
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(a).x, 50.0F);
  EXPECT_FLOAT_EQ(size(text).x,
                  engine::measureText(*font, "Hello", 20).width);  // overflows
}

TEST_F(LayoutTest, TextFieldsShrinkToTheirRow) {
  // The sandbox case: a label and a growing field whose placeholder is wider than the row.
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .gap = 10});
  row.set<LayoutItem>({SizeRule::fixed(200), SizeRule::fit()});
  fixed(row, 40, 10);
  const flecs::entity field = item(row, {SizeRule::grow(), SizeRule::fit()})
      .set<engine::TextField>({.size = 16, .placeholder = "Hello Cancel Hello Cancel Hello"});
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(field).x, 150.0F);
  // ...but not below one em plus padding.
  row.set<LayoutItem>({SizeRule::fixed(60), SizeRule::fit()});
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(field).x, 16.0F + 16.0F);
  // The row reports the narrowest its content can be: label + gap + one em + padding.
  EXPECT_FLOAT_EQ(row.get<engine::LayoutRect>().contentMin.x, 40.0F + 10.0F + 32.0F);
}

TEST_F(LayoutTest, MaxSizeCapsGrowingAndTheRestGoesToTheOthers) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({SizeRule::fixed(300), SizeRule::fixed(50)});
  const flecs::entity a = item(row, {.width = SizeRule::grow(), .height = SizeRule::fixed(10), .maxSize = {50, 1e9F}});
  const flecs::entity b = item(row, {SizeRule::grow(), SizeRule::fixed(10)});
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(a).x, 50.0F);
  EXPECT_FLOAT_EQ(size(b).x, 250.0F);
}

TEST_F(LayoutTest, MinAndMaxClampFitAndStretch) {
  const flecs::entity column = container({}, {.direction = LayoutDirection::Column,
                                              .align = engine::LayoutAlign::Stretch});
  column.set<LayoutItem>({SizeRule::fixed(300), SizeRule::fit()});
  const flecs::entity capped = item(column, {.maxSize = {100, 1e9F}});
  const flecs::entity raised = item(column, {.minSize = {-1, 30}});
  layout(column, {800, 600});
  EXPECT_FLOAT_EQ(size(capped).x, 100.0F);   // stretch stops at the maximum
  EXPECT_FLOAT_EQ(size(raised).y, 30.0F);    // fit (0) raised to the minimum
  EXPECT_FLOAT_EQ(size(column).y, 30.0F);
}

TEST_F(LayoutTest, WideItemsAreNarrowedAcrossAndShrinkInside) {
  const flecs::entity column = container({}, {.direction = LayoutDirection::Column});
  column.set<LayoutItem>({SizeRule::fixed(200), SizeRule::fit()});
  const flecs::entity row = container(column, {.direction = LayoutDirection::Row});
  const flecs::entity a = item(row, {.width = SizeRule::fixed(150), .height = SizeRule::fixed(10), .minSize = {0, -1}});
  const flecs::entity b = item(row, {.width = SizeRule::fixed(150), .height = SizeRule::fixed(10), .minSize = {0, -1}});
  layout(column, {800, 600});
  EXPECT_FLOAT_EQ(size(row).x, 200.0F);
  EXPECT_FLOAT_EQ(size(a).x, 100.0F);
  EXPECT_FLOAT_EQ(size(b).x, 100.0F);
}

TEST_F(LayoutTest, ScrollContainersShrinkAlongTheirAxisAndScrollTheRest) {
  engine::registerScrollComponents(world);
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({SizeRule::fixed(200), SizeRule::fixed(50)});
  const flecs::entity strip = container(row, {.direction = LayoutDirection::Row});
  strip.set<engine::ScrollContainer>({.vertical = false, .horizontal = true});
  fixed(strip, 300, 20);
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(strip).x, 200.0F);
  EXPECT_EQ(strip.get<engine::ScrollContainer>().maxOffset(), glm::vec2(100, 0));
}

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

// --- Wrapping rows, pushed items, percentages ---

TEST_F(LayoutTest, WrappingRowsBreakItemsIntoLinesAndTakeTheirHeight) {
  const flecs::entity column = container({}, {.direction = LayoutDirection::Column});
  const flecs::entity row = container(column, {.direction = LayoutDirection::Row, .padding = {5, 5, 5, 5}, .gap = 10,
                                               .wrap = true},
                                      {SizeRule::grow(), SizeRule::fit()});
  const flecs::entity a = fixed(row, 40, 20);
  const flecs::entity b = fixed(row, 40, 30);
  const flecs::entity c = fixed(row, 40, 10);
  const flecs::entity d = fixed(row, 60, 20);
  const flecs::entity below = fixed(column, 10, 10);
  layout(column, {110, 400});  // 100 inside the row's padding

  EXPECT_EQ(position(a), glm::vec2(5, 5));
  EXPECT_EQ(position(b), glm::vec2(55, 5));
  EXPECT_EQ(position(c), glm::vec2(5, 45));  // the next line: below the 30 high b and the gap
  EXPECT_EQ(position(d), glm::vec2(5, 65));  // 40 + 10 + 60 > 100: a line of its own
  EXPECT_EQ(size(row), glm::vec2(110, 5 + 30 + 10 + 10 + 10 + 20 + 5));
  EXPECT_EQ(position(below).y, size(row).y);  // the row's height pushes what follows
  // It can get as narrow as its widest item.
  EXPECT_EQ(row.get<engine::LayoutRect>().contentMin.x, 5 + 60 + 5);
}

TEST_F(LayoutTest, ItemsAreAlignedAndStretchedWithinTheirLine) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .gap = 10,
                                           .align = LayoutAlign::Center, .wrap = true});
  const flecs::entity a = fixed(row, 40, 20);
  fixed(row, 40, 30);
  const flecs::entity c = fixed(row, 80, 10);
  const flecs::entity grows = item(row, {SizeRule::grow(), SizeRule::fixed(10)});
  layout(row, {100, 200});
  EXPECT_EQ(position(a).y, 5.0F);    // centered in the 30 high first line
  EXPECT_EQ(position(c).y, 40.0F);   // second line
  EXPECT_EQ(position(grows), glm::vec2(90, 40));  // its basis is 0: it fits beside c
  EXPECT_EQ(size(grows).x, 10.0F);  // and grows into the rest of that line

  // Stretch: to the line's size across.
  const flecs::entity stretched = container({}, {.direction = LayoutDirection::Row, .align = LayoutAlign::Stretch,
                                                 .wrap = true});
  const flecs::entity tall = fixed(stretched, 40, 30);
  const flecs::entity fits = item(stretched, {SizeRule::fixed(40), SizeRule::fit()});
  const flecs::entity next = item(stretched, {SizeRule::fixed(40), SizeRule::fit()});
  layout(stretched, {100, 200});
  EXPECT_EQ(size(tall).y, 30.0F);
  EXPECT_EQ(size(fits).y, 30.0F);
  EXPECT_EQ(position(next), glm::vec2(0, 30));  // a line of its own, 0 high
}

TEST_F(LayoutTest, AWrappingColumnContinuesToTheRight) {
  const flecs::entity column = container({}, {.direction = LayoutDirection::Column, .gap = 5, .wrap = true});
  const flecs::entity a = fixed(column, 20, 40);
  const flecs::entity b = fixed(column, 30, 40);
  const flecs::entity c = fixed(column, 20, 40);
  layout(column, {200, 90});
  EXPECT_EQ(position(b), glm::vec2(0, 45));
  EXPECT_EQ(position(c), glm::vec2(35, 0));  // the first line is as wide as b
  EXPECT_EQ(position(a), glm::vec2(0, 0));
}

TEST_F(LayoutTest, ItemsPushedToTheEndTakeTheLeftoverSpace) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .gap = 10,
                                           .justify = LayoutJustify::Center});
  const flecs::entity a = fixed(row, 40, 10);
  const flecs::entity b = item(row, {.width = SizeRule::fixed(40), .height = SizeRule::fixed(10), .pushToEnd = true});
  const flecs::entity c = fixed(row, 40, 10);
  layout(row, {300, 50});
  // 300 - 3 x 40 - 2 x 10 = 160 before b; justify has nothing left to spend.
  EXPECT_EQ(position(a).x, 0.0F);
  EXPECT_EQ(position(b).x, 210.0F);
  EXPECT_EQ(position(c).x, 260.0F);

  c.ensure<LayoutItem>().pushToEnd = true;  // two share it
  layout(row, {300, 50});
  EXPECT_EQ(position(b).x, 130.0F);
  EXPECT_EQ(position(c).x, 260.0F);

  // Nothing left over: they just follow.
  layout(row, {140, 50});
  EXPECT_EQ(position(b).x, 50.0F);
}

TEST_F(LayoutTest, PushingActsWithinTheLineOfAWrappingRow) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .wrap = true});
  fixed(row, 60, 10);
  fixed(row, 60, 10);
  const flecs::entity pushed = item(row, {.width = SizeRule::fixed(30), .height = SizeRule::fixed(10), .pushToEnd = true});
  layout(row, {100, 100});
  EXPECT_EQ(position(pushed), glm::vec2(70, 10));  // at the end of the second line
}

TEST_F(LayoutTest, PercentSizesAreSharesOfTheParentsInnerSize) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .padding = {10, 10, 10, 10},
                                           .gap = 10, .align = LayoutAlign::Stretch});
  const flecs::entity quarter = item(row, {SizeRule::percent(25), SizeRule::percent(50)});
  const flecs::entity rest = item(row, {SizeRule::grow(), SizeRule::fit()});
  layout(row, {220, 100});  // 200 x 80 inside
  EXPECT_EQ(size(quarter), glm::vec2(50, 40));  // not stretched across
  EXPECT_EQ(size(rest), glm::vec2(140, 80));
  EXPECT_EQ(position(rest).x, 70.0F);

  layout(row, {420, 100});  // follows the parent
  EXPECT_EQ(size(quarter).x, 100.0F);

  // Never below the content's automatic minimum.
  const flecs::entity label = world.entity().child_of(row).set<engine::TextVisual>({.text = "Cancel", .size = 20});
  label.set<LayoutItem>({SizeRule::percent(1), SizeRule::fit()});
  layout(row, {420, 100});
  EXPECT_GT(size(label).x, 40.0F);
}

TEST_F(LayoutTest, APercentRootIsAShareOfTheAvailableSize) {
  const flecs::entity root = container({}, {});
  root.set<LayoutItem>({SizeRule::percent(50), SizeRule::percent(25)});
  layout(root, {400, 200});
  EXPECT_EQ(size(root), glm::vec2(200, 50));
}

// --- Grids and alignSelf ---

TEST_F(LayoutTest, GridColumnsAreAsWideAsTheirWidestCellAndGrowColumnsTakeTheRest) {
  const flecs::entity form = container({}, {.padding = {10, 10, 10, 10}, .gap = 8, .align = LayoutAlign::Center,
                                            .columns = {SizeRule::fit(), SizeRule::grow()}});
  const flecs::entity caption1 = fixed(form, 40, 10);
  const flecs::entity field1 = item(form, {SizeRule::grow(), SizeRule::fixed(20)});
  const flecs::entity caption2 = fixed(form, 60, 10);
  const flecs::entity field2 = fixed(form, 50, 30);
  layout(form, {300, 200});  // 280 inside: 60 + 8 + 212

  EXPECT_EQ(position(caption1), glm::vec2(10, 15));  // centered in its 20 high row
  EXPECT_EQ(position(field1), glm::vec2(78, 10));    // the second column starts after the widest caption
  EXPECT_EQ(size(field1), glm::vec2(212, 20));        // grow fills its cell
  EXPECT_EQ(position(caption2), glm::vec2(10, 48));  // row 2: 10 + 20 + 8, centered in 30
  EXPECT_EQ(position(field2), glm::vec2(78, 38));
  EXPECT_EQ(size(field2).x, 50.0F);  // a fixed width is kept

  // Its fit size: the columns' widest cells and the rows' tallest.
  form.set<LayoutItem>({});
  layout(form, {300, 200});
  EXPECT_EQ(size(form), glm::vec2(10 + 60 + 8 + 50 + 10, 10 + 20 + 8 + 30 + 10));
}

TEST_F(LayoutTest, GridColumnsCanBeFixedOrPercentAndCellsJustifyAndAlign) {
  const flecs::entity grid = container({}, {.gap = 0, .align = LayoutAlign::End, .justify = LayoutJustify::Center,
                                            .columns = {SizeRule::fixed(100), SizeRule::percent(25), SizeRule::grow()}});
  const flecs::entity a = fixed(grid, 20, 10);
  const flecs::entity b = fixed(grid, 20, 40);
  const flecs::entity c = item(grid, {.width = SizeRule::fixed(20), .height = SizeRule::fixed(10),
                                      .alignSelf = LayoutAlign::Start});
  const flecs::entity d = fixed(grid, 20, 10);  // second row, first column
  layout(grid, {400, 200});
  EXPECT_EQ(position(a), glm::vec2(40, 30));   // centered in 100, at the bottom of the 40 high row
  EXPECT_EQ(position(b), glm::vec2(140, 0));   // the 25 % column is 100 wide
  EXPECT_EQ(position(c), glm::vec2(290, 0));   // the grow column: 200; alignSelf Start
  EXPECT_EQ(position(d), glm::vec2(40, 40));
}

TEST_F(LayoutTest, GridColumnsShrinkToTheirMinimumWithoutRoom) {
  const flecs::entity grid = container({}, {.gap = 10, .columns = {SizeRule::fit(), SizeRule::fit()}});
  const flecs::entity left = item(grid, {.width = SizeRule::fit(), .height = SizeRule::fixed(10), .minSize = {20, -1}});
  const flecs::entity wide = world.entity().child_of(grid);
  wide.set<LayoutContainer>({}).set<LayoutItem>({.width = SizeRule::fit(), .height = SizeRule::fit(), .minSize = {30, -1}});
  fixed(wide, 100, 10).set<LayoutItem>({.width = SizeRule::fixed(100), .height = SizeRule::fixed(10), .minSize = {0, -1}});
  layout(grid, {90, 100});  // 80 for the columns: 20 + 100 is 40 too many
  EXPECT_EQ(size(left).x, 20.0F);   // already at its minimum
  EXPECT_EQ(position(wide).x, 30.0F);
  EXPECT_EQ(size(wide).x, 60.0F);   // gives up the 40
  layout(grid, {40, 100});
  EXPECT_EQ(size(wide).x, 30.0F);   // never below its minimum
}

TEST_F(LayoutTest, AlignSelfOverridesTheContainersAlign) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .align = LayoutAlign::Center});
  fixed(row, 10, 40);
  const flecs::entity top = item(row, {.width = SizeRule::fixed(10), .height = SizeRule::fixed(10),
                                       .alignSelf = LayoutAlign::Start});
  const flecs::entity stretched = item(row, {.width = SizeRule::fixed(10), .height = SizeRule::fit(),
                                             .alignSelf = LayoutAlign::Stretch});
  const flecs::entity centered = fixed(row, 10, 10);
  layout(row, {100, 40});
  EXPECT_EQ(position(top).y, 0.0F);
  EXPECT_EQ(size(stretched).y, 40.0F);
  EXPECT_EQ(position(centered).y, 15.0F);
}

}  // namespace
