// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <vector>

#include "plum/assets/font_cache.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/text/text_editor.hpp"
#include "plum/text/text_layout.hpp"
#include "mocks.hpp"
#include "test_paths.hpp"

namespace {

using plum::LayoutAlign;
using plum::LayoutContainer;
using plum::LayoutDirection;
using plum::LayoutItem;
using plum::LayoutJustify;
using plum::SizeRule;
using plum::Transform2D;
using ::testing::_;
using ::testing::NiceMock;

const std::filesystem::path kFonts = plum::testing_support::testAssets() / "fonts";

class LayoutTest : public ::testing::Test {
 protected:
  void SetUp() override {
    plum::registerSceneComponents(world);
    plum::registerLayoutComponents(world);
    const std::u32string text = U"OK Cancel Hello";
    font = std::make_shared<plum::SlugFont>(plum::FontFace{kFonts / "Inter-Regular.ttf"}, text);
    ON_CALL(renderer, font(_)).WillByDefault([this](plum::FontId) { return font; });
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
    plum::updateLayout(root, available, renderer);
  }

  static glm::vec2 position(flecs::entity e) { return e.get<Transform2D>().position; }
  static glm::vec2 size(flecs::entity e) { return e.get<plum::LayoutRect>().size; }

  flecs::world world;
  NiceMock<plum::testing_support::MockRenderer> renderer;
  std::shared_ptr<plum::SlugFont> font;
};

// --- What takes part in a layout ---

TEST_F(LayoutTest, VisualsAndLayoutComponentsBringATransform) {
  const flecs::entity box = world.entity().set<plum::BoxVisual>({});
  const flecs::entity text = world.entity().set<plum::TextVisual>({});
  const flecs::entity item = world.entity().set<LayoutItem>({});
  const flecs::entity row = world.entity().set<LayoutContainer>({});
  for (const flecs::entity e : {box, text, item, row}) {
    EXPECT_TRUE(e.has<Transform2D>());
    EXPECT_TRUE(e.has(flecs::OrderedChildren));  // Transform2D's own trait comes along too
  }
}

TEST_F(LayoutTest, ChildrenAreItemsUnlessFloatingOrWithoutATransform) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .gap = 10});
  const flecs::entity a = world.entity().child_of(row).set<plum::TextVisual>({.text = "OK", .size = 20});
  const flecs::entity free = world.entity().child_of(row).set<Transform2D>({.position = {7, 8}}).add<plum::Floating>();
  const flecs::entity b = fixed(row, 30, 10);
  const flecs::entity plain = world.entity().child_of(row);  // no transform: not drawn, not laid out
  layout(row, {500, 100});
  EXPECT_TRUE(a.has<plum::LayoutRect>());
  EXPECT_NEAR(position(b).x, size(a).x + 10.0F, 0.5F);  // the floating child took no space (positions snap to pixels)
  EXPECT_EQ(position(free), glm::vec2(7, 8));
  EXPECT_FALSE(free.has<plum::LayoutRect>());
  EXPECT_FALSE(plain.has<plum::LayoutRect>());
  EXPECT_TRUE(plum::isLayoutItem(a));
  EXPECT_FALSE(plum::isLayoutItem(free));
  EXPECT_FALSE(plum::isLayoutItem(plain));
  EXPECT_EQ(plum::layoutItemOf(a).width.kind, SizeRule::Kind::Fit);  // the default rules

  // Becoming Floating later drops the rect layout gave it.
  a.add<plum::Floating>();
  EXPECT_FALSE(a.has<plum::LayoutRect>());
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
  const flecs::entity label = item(row, {}).set<plum::TextVisual>({.text = "Cancel", .size = 20});
  layout(row, {500, 500});

  const plum::TextMetrics m = plum::measureText(*font, "Cancel", 20);
  EXPECT_FLOAT_EQ(size(label).x, m.width);
  EXPECT_FLOAT_EQ(size(label).y, m.height);
  EXPECT_FLOAT_EQ(size(row).x, m.width + 12);
}

TEST_F(LayoutTest, PathsAreSizedFromTheOriginToTheirFarEnd) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .gap = 5});
  row.set<LayoutItem>({});
  plum::Path path;
  path.moveTo({10, 5}).lineTo({30, 20});
  const flecs::entity drawn = item(row, {}).set<plum::PathVisual>({.path = path, .stroke = plum::Stroke{.width = 4}});
  const flecs::entity after = fixed(row, 10, 10);
  layout(row, {500, 500});
  EXPECT_EQ(size(drawn), glm::vec2(32, 22));
  EXPECT_EQ(position(after).x, 37.0F);
  // A given size counts instead; without a stroke, and with none of it past the origin.
  drawn.set<LayoutItem>({SizeRule::fixed(12), SizeRule::fixed(8)});
  layout(row, {500, 500});
  EXPECT_EQ(size(drawn), glm::vec2(12, 8));  // however far it draws
  EXPECT_EQ(drawn.get<plum::LayoutRect>().contentMin, glm::vec2(0, 0));
  drawn.set<LayoutItem>({}).set<plum::PathVisual>({.path = path, .fill = glm::vec4{1}});
  layout(row, {500, 500});
  EXPECT_EQ(size(drawn), glm::vec2(30, 20));
  plum::Path before;
  before.moveTo({-30, -20}).lineTo({-10, 6});
  drawn.set<plum::PathVisual>({.path = before, .stroke = plum::Stroke{.widths = {{0, 2}, {1, 6}}}});
  layout(row, {500, 500});
  EXPECT_EQ(size(drawn), glm::vec2(0, 9));
}

TEST_F(LayoutTest, TextIsMeasuredWithItsFeatures) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({});
  const flecs::entity plain = item(row, {}).set<plum::TextVisual>({.text = "111", .size = 20});
  const flecs::entity tabular =
      item(row, {}).set<plum::TextVisual>({.text = "111", .size = 20, .features = "tnum"});
  layout(row, {500, 500});
  EXPECT_FLOAT_EQ(size(tabular).x, plum::measureText(*font, "111", 20, "tnum").width);
  EXPECT_GT(size(tabular).x, size(plain).x);  // tabular ones are wider than proportional ones
}

TEST_F(LayoutTest, MeasuresCharactersTheFontHasNotBuiltYet) {
  const std::uint32_t enye = plum::FontFace{kFonts / "Inter-Regular.ttf"}.glyphIndex(U'\u00F1');
  ASSERT_NE(enye, 0U);
  ASSERT_EQ(font->data().findGlyph(enye), nullptr);  // "ñ" is not in the initial set
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({});
  const flecs::entity label = item(row, {}).set<plum::TextVisual>({.text = "Se\xC3\xB1" "or", .size = 20});
  layout(row, {500, 500});
  EXPECT_NE(font->data().findGlyph(enye), nullptr);  // built on demand by shaping
  EXPECT_FLOAT_EQ(size(label).x, plum::measureText(*font, "Se\xC3\xB1" "or", 20).width);
}

TEST_F(LayoutTest, ImagesFitToTheirSize) {
  const flecs::entity column = container({}, {});
  column.set<LayoutItem>({});
  item(column, {}).set<plum::ImageVisual>({.size = {24, 16}});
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
  fixed(row, 30, 10).add<plum::Hidden>();
  const flecs::entity b = fixed(row, 30, 10);
  layout(row, {200, 50});
  EXPECT_EQ(position(b).x, 0.0F);
}

TEST_F(LayoutTest, LaidOutVisualsFillTheirRectFromTheTopLeft) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .padding = {10, 10, 0, 0}});
  item(row, {SizeRule::fixed(80), SizeRule::fixed(30)})
      .set<plum::BoxVisual>({.size = {5, 5}, .pivot = {0.5F, 0.5F}})  // ignored when laid out
      .set<plum::TextVisual>({.text = "OK", .size = 20});
  plum::Box box;
  plum::Text text;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& b) { box = b; });
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const plum::Text& t) { text = t; });
  layout(row, {200, 100});
  plum::renderScene(row, renderer);

  EXPECT_EQ(box.size, glm::vec2(80, 30));
  EXPECT_EQ(box.center, glm::vec2(40, 15));
  const glm::vec2 corner{box.transform * glm::vec3{box.center - (box.size * 0.5F), 1.0F}};
  EXPECT_EQ(corner, glm::vec2(10, 10));
  EXPECT_FLOAT_EQ(text.position.y, font->metrics().ascender * 20.0F);  // first baseline
}

// --- Text alignment and wrapping ---

TEST_F(LayoutTest, WrappingTextTakesTheHeightOfItsLinesAndPushesTheContainer) {
  const flecs::entity column = container({}, {.direction = LayoutDirection::Column,
                                              .align = plum::LayoutAlign::Stretch});
  column.set<LayoutItem>({SizeRule::fixed(120), SizeRule::fit()});
  const flecs::entity label = item(column, {}).set<plum::TextVisual>(
      {.text = "Hello Cancel Hello Cancel Hello", .size = 20, .wrap = true});
  const flecs::entity below = fixed(column, 50, 10);
  layout(column, {800, 600});
  const float lineHeight = plum::measureText(*font, "Hello", 20).lineHeight;
  const auto lines = plum::wrapLines(*font, "Hello Cancel Hello Cancel Hello", 20, 120);
  ASSERT_GT(lines.size(), 1U);
  EXPECT_FLOAT_EQ(size(label).x, 120.0F);
  EXPECT_FLOAT_EQ(size(label).y, static_cast<float>(lines.size()) * lineHeight);
  EXPECT_NEAR(position(below).y, size(label).y, 0.5F);  // moved down by the second pass (whole pixels)
  EXPECT_FLOAT_EQ(size(column).y, size(label).y + 10.0F);
  // It can shrink to its widest word, not further.
  EXPECT_FLOAT_EQ(label.get<plum::LayoutRect>().contentMin.x,
                  plum::measureText(*font, "Cancel", 20).width);
}

TEST_F(LayoutTest, WrappingTextWithoutSpacesGetsAsNarrowAsItsWidestPiece) {
  font->setFallbacks({std::make_shared<plum::SlugFont>(plum::FontFace{kFonts / "NotoSansCJK-Regular.otf"})});
  // "Japanese is written without spaces." in Japanese; the full stop stays with its character.
  const std::string text = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAF\xE7\xA9\xBA\xE7\x99\xBD\xE3\x81\xAA\xE3\x81\x97\xE3\x80\x82";
  const flecs::entity column = container({}, {.direction = LayoutDirection::Column, .align = plum::LayoutAlign::Stretch});
  column.set<LayoutItem>({SizeRule::fixed(10), SizeRule::fit()});
  const flecs::entity label = item(column, {}).set<plum::TextVisual>({.text = text, .size = 20, .wrap = true});
  layout(column, {800, 600});
  const float lineHeight = plum::measureText(*font, text, 20).lineHeight;
  EXPECT_FLOAT_EQ(label.get<plum::LayoutRect>().contentMin.x, 40.0F);  // two characters of an em
  EXPECT_FLOAT_EQ(size(label).y, 5.0F * lineHeight);  // two characters a line, the last with its stop
  column.set<LayoutItem>({SizeRule::fixed(101), SizeRule::fit()});
  layout(column, {800, 600});
  EXPECT_FLOAT_EQ(size(label).y, 2.0F * lineHeight);
}

TEST_F(LayoutTest, WrappingTextInAWideRowStaysOnOneLine) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  const flecs::entity label = item(row, {}).set<plum::TextVisual>({.text = "Hello Cancel", .size = 20, .wrap = true});
  layout(row, {800, 600});
  const plum::TextMetrics m = plum::measureText(*font, "Hello Cancel", 20);
  EXPECT_FLOAT_EQ(size(label).x, m.width);
  EXPECT_FLOAT_EQ(size(label).y, m.height);
}

TEST_F(LayoutTest, AlignedTextIsPlacedInsideItsRect) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  const flecs::entity centered = item(row, {SizeRule::fixed(200), SizeRule::fit()})
      .set<plum::TextVisual>({.text = "OK", .size = 20, .align = plum::TextAlign::Center});
  std::vector<plum::Text> texts;
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const plum::Text& t) { texts.push_back(t); });
  layout(row, {800, 600});
  plum::renderScene(row, renderer);
  ASSERT_EQ(texts.size(), 1U);
  const float width = plum::measureText(*font, "OK", 20).width;
  EXPECT_FLOAT_EQ(texts[0].position.x, (200.0F - width) * 0.5F);

  texts.clear();
  centered.ensure<plum::TextVisual>().align = plum::TextAlign::End;
  plum::renderScene(row, renderer);
  EXPECT_FLOAT_EQ(texts[0].position.x, 200.0F - width);
}

TEST_F(LayoutTest, WrappedLinesAreDrawnOneBelowTheOther) {
  const flecs::entity column = container({}, {.direction = LayoutDirection::Column,
                                              .align = plum::LayoutAlign::Stretch});
  column.set<LayoutItem>({SizeRule::fixed(120), SizeRule::fit()});
  item(column, {}).set<plum::TextVisual>(
      {.text = "Hello Cancel Hello", .size = 20, .align = plum::TextAlign::Right, .wrap = true});
  std::vector<plum::Text> texts;
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const plum::Text& t) { texts.push_back(t); });
  layout(column, {800, 600});
  plum::renderScene(column, renderer);
  ASSERT_GE(texts.size(), 2U);
  const float lineHeight = plum::measureText(*font, "Hello", 20).lineHeight;
  EXPECT_FLOAT_EQ(texts[1].position.y - texts[0].position.y, lineHeight);
  // Right aligned, trailing spaces not counted: each line ends at the right edge.
  const std::string_view first = texts[0].utf8;
  EXPECT_NEAR(texts[0].position.x + plum::measureText(*font, first.substr(0, first.find_last_not_of(' ') + 1), 20).width,
              120.0F, 1e-3F);
}

// Texts and boxes drawn, with the ranges copied: they are only valid during the call.
struct DrawnText {
  std::string text;
  glm::vec2 position{};
  std::vector<plum::TextColorRange> colors;
  plum::TextDirection direction{};
};

class TextSpansTest : public LayoutTest {
 protected:
  void SetUp() override {
    LayoutTest::SetUp();
    ON_CALL(renderer, drawText(_)).WillByDefault([this](const plum::Text& t) {
      texts.push_back({std::string{t.utf8}, t.position, {t.colors.begin(), t.colors.end()}, t.direction});
    });
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const plum::Box& b) { boxes.push_back(b); });
  }
  flecs::entity draw(plum::TextVisual text, float width = 400.0F) {
    const flecs::entity column = container({}, {.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch});
    column.set<LayoutItem>({SizeRule::fixed(width), SizeRule::fit()});
    const flecs::entity label = item(column, {}).set<plum::TextVisual>(std::move(text));
    layout(column, {800, 600});
    texts.clear();
    boxes.clear();
    plum::renderScene(column, renderer);
    return label;
  }
  [[nodiscard]] float widthOf(std::string_view text) const { return plum::measureText(*font, text, 20).width; }

  static constexpr glm::vec4 kRed{1, 0, 0, 1};
  static constexpr glm::vec4 kBlue{0, 0, 1, 1};
  std::vector<DrawnText> texts;
  std::vector<plum::Box> boxes;
};

TEST_F(TextSpansTest, AWrappedSpanColorsItsPartOfEachLine) {
  // "Cancel Hello" is red; the break comes in the middle of it.
  draw({.text = "Hello Cancel Hello", .size = 20, .wrap = true, .spans = {{.begin = 6, .end = 18, .color = kRed}}},
       widthOf("Hello Cancel ") + 1.0F);
  ASSERT_EQ(texts.size(), 2U);
  ASSERT_EQ(texts[0].colors.size(), 1U);
  EXPECT_EQ(texts[0].colors[0].begin, 6U);
  EXPECT_EQ(texts[0].colors[0].end, 12U);  // without the space the line broke at
  EXPECT_EQ(texts[0].colors[0].color, kRed);
  ASSERT_EQ(texts[1].colors.size(), 1U);
  EXPECT_EQ(texts[1].colors[0].begin, 0U);  // counted from the line's start
  EXPECT_EQ(texts[1].colors[0].end, 5U);
}

TEST_F(TextSpansTest, AThemeRoleIsLookedUpWhenDrawn) {
  draw({.text = "Hello", .size = 20, .spans = {{.begin = 0, .end = 5, .color = kRed, .role = plum::ThemeColor::Accent}}});
  ASSERT_EQ(texts.size(), 1U);
  ASSERT_EQ(texts[0].colors.size(), 1U);
  EXPECT_EQ(texts[0].colors[0].color, plum::Theme::dark()[plum::ThemeColor::Accent]);
}

TEST_F(TextSpansTest, UnderlinesRunUnderTheirPartInItsColor) {
  draw({.text = "Hello Cancel", .size = 20, .spans = {{.begin = 6, .end = 12, .color = kRed, .underline = true}}});
  ASSERT_EQ(boxes.size(), 1U);
  const float left = widthOf("Hello Cancel") - widthOf("Cancel");
  EXPECT_NEAR(boxes[0].center.x - (boxes[0].size.x * 0.5F), left, 0.5F);
  EXPECT_NEAR(boxes[0].size.x, widthOf("Cancel"), 0.5F);
  EXPECT_GT(boxes[0].center.y, texts.at(0).position.y);  // below the baseline
  EXPECT_EQ(boxes[0].color, kRed);
}

TEST_F(TextSpansTest, TheLastSpanWinsAndAnUnderlineChangesColorWithIt) {
  draw({.text = "Hello Cancel", .size = 20, .color = kBlue, .spans = {{.begin = 0, .end = 12, .underline = true}, {.begin = 6, .end = 12, .color = kRed}}});
  ASSERT_EQ(boxes.size(), 2U);
  EXPECT_EQ(boxes[0].color, kBlue);
  EXPECT_EQ(boxes[1].color, kRed);
  EXPECT_NEAR(boxes[0].center.x + (boxes[0].size.x * 0.5F), boxes[1].center.x - (boxes[1].size.x * 0.5F), 1e-3F);
}

TEST_F(TextSpansTest, SpansPastTheTextOrInsideACharacterDoNoHarm) {
  // The umlaut is two bytes, 1 and 2.
  draw({.text = "H\u00E4l", .size = 20, .spans = {{.begin = 2, .end = 900, .color = kRed, .underline = true}, {.begin = 50, .end = 60, .underline = true}, {.begin = 3, .end = 1, .underline = true}}});
  ASSERT_EQ(texts.size(), 1U);
  EXPECT_LE(texts[0].colors.at(0).end, 4U);
  ASSERT_EQ(boxes.size(), 1U);
}

TEST_F(TextSpansTest, SpansDoNotChangeTheSize) {
  const glm::vec2 plain = size(draw({.text = "Hello Cancel", .size = 20}));
  EXPECT_EQ(size(draw({.text = "Hello Cancel", .size = 20, .spans = {{.begin = 2, .end = 7, .color = kRed, .underline = true}}})), plain);
}

fruit::Component<plum::IFontCache> getOffsetTestFonts(plum::IRenderer* renderer, plum::AssetConfig* config) {
  return fruit::createComponent().bindInstance(*renderer).bindInstance(*config).install(plum::getFontCacheComponent);
}

// With a font cache: textOffsetAt() has no renderer to ask for a font.
class TextOffsetTest : public TextSpansTest {
 protected:
  void SetUp() override {
    TextSpansTest::SetUp();
    ON_CALL(renderer, addFont(_)).WillByDefault([this](const std::shared_ptr<plum::SlugFont>&) {
      return static_cast<plum::FontId>(++ids);
    });
    injector.emplace(getOffsetTestFonts, static_cast<plum::IRenderer*>(&renderer), &config);
    cache = injector->get<plum::IFontCache*>();
    inter = cache->load("fonts/Inter-Regular.ttf");
    font = inter.font();
  }
  void TearDown() override {
    world.each([](flecs::entity, plum::TextVisual& text) { text.font = {}; });  // before the cache goes
    inter = {};
  }
  int ids{0};
  plum::AssetConfig config{plum::testing_support::testAssets()};
  std::optional<fruit::Injector<plum::IFontCache>> injector;
  plum::IFontCache* cache{};
  plum::FontHandle inter;
};

TEST_F(TextOffsetTest, FindsTheCharacterUnderAPoint) {
  const flecs::entity label = draw({.font = inter, .text = "Hello Cancel Hello", .size = 20, .wrap = true}, widthOf("Hello Cancel ") + 1.0F);
  const float lineHeight = plum::measureText(*font, "Hello", 20).lineHeight;
  const auto at = [&](glm::vec2 point) { return plum::textOffsetAt(label, point); };
  EXPECT_EQ(at({1.0F, 5.0F}), 0U);
  EXPECT_EQ(at({widthOf("Hello ") + 2.0F, 5.0F}), 6U);
  EXPECT_EQ(at({2.0F, lineHeight + 5.0F}), 13U);  // the second line
  EXPECT_EQ(at({widthOf("Hello") + 5.0F, lineHeight + 5.0F}), std::nullopt) << "behind its end";
  EXPECT_EQ(at({2.0F, -1.0F}), std::nullopt);
  EXPECT_EQ(at({2.0F, (2.0F * lineHeight) + 1.0F}), std::nullopt);
}

TEST_F(TextOffsetTest, FindsTheCharacterOfATurnedAndScaledText) {
  const flecs::entity label = world.entity()
                                  .set<Transform2D>({.position = {100, 100}, .rotation = std::numbers::pi_v<float> / 2, .scale = {2, 2}})
                                  .set<plum::TextVisual>({.font = inter, .text = "Hello Cancel", .size = 20});
  plum::renderScene(label, renderer);
  // Turned by a quarter, the text runs down from its pen; its top is to the right.
  const float along = 2.0F * (widthOf("Hello ") + 2.0F);
  EXPECT_EQ(plum::textOffsetAt(label, {110.0F, 100.0F + along}), 6U);
  EXPECT_EQ(plum::textOffsetAt(label, {100.0F + along, 90.0F}), std::nullopt) << "where it would be upright";
}

TEST_F(TextOffsetTest, FindsTheCharacterOfARightToLeftText) {
  inter.setFallbacks({cache->load("fonts/NotoSansHebrew-Regular.ttf")});
  const flecs::entity label = draw({.font = inter, .text = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", .size = 20}, 300.0F);
  const float width = widthOf(label.get<plum::TextVisual>().text);
  EXPECT_EQ(plum::textOffsetAt(label, {299.0F, 5.0F}), 0U);  // starts at the right edge
  EXPECT_EQ(plum::textOffsetAt(label, {301.0F - width, 5.0F}), 6U);
  EXPECT_EQ(plum::textOffsetAt(label, {299.0F - width, 5.0F}), std::nullopt);
}

TEST_F(TextOffsetTest, AllLinesOfAParagraphStartOnItsSide) {
  inter.setFallbacks({cache->load("fonts/NotoSansHebrew-Regular.ttf")});
  const std::string shalom = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";
  // The second line has Latin words only, and its full stop stands on the left, at its end.
  const std::string text = shalom + " Hello Cancel.";
  const float width = widthOf(shalom + " Hello") + 5.0F;
  const flecs::entity label = draw({.font = inter, .text = text, .size = 20, .wrap = true}, width);
  const std::vector<plum::TextArea> second = plum::textAreas(label, 15, text.size());
  ASSERT_EQ(second.size(), 1U);
  EXPECT_NEAR(second[0].min.x + second[0].size.x, width, 0.5F);
  EXPECT_NEAR(plum::textAreas(label, text.size() - 1, text.size()).at(0).min.x, second[0].min.x, 1e-3F);
  ASSERT_EQ(texts.size(), 2U);
  EXPECT_EQ(texts[1].direction, plum::TextDirection::RightToLeft);
  // Given for a text that cannot tell; End is the other side.
  const flecs::entity number = draw({.font = inter, .text = "12", .size = 20, .direction = plum::TextDirection::RightToLeft}, 300.0F);
  EXPECT_NEAR(plum::textAreas(number).at(0).min.x, 300.0F - widthOf("12"), 0.5F);
  const flecs::entity atEnd =
      draw({.font = inter, .text = "12", .size = 20, .align = plum::TextAlign::End, .direction = plum::TextDirection::RightToLeft}, 300.0F);
  EXPECT_NEAR(plum::textAreas(atEnd).at(0).min.x, 0.0F, 1e-3F);
}

TEST_F(TextOffsetTest, AreasCoverAPartOnEachOfItsLines) {
  const flecs::entity label = draw({.font = inter, .text = "Hello Cancel Hello", .size = 20, .wrap = true}, widthOf("Hello Cancel ") + 1.0F);
  const plum::TextMetrics m = plum::measureText(*font, "Hello", 20);
  const std::vector<plum::TextArea> areas = plum::textAreas(label, 6, 16);  // "Cancel Hel"
  ASSERT_EQ(areas.size(), 2U);
  EXPECT_NEAR(areas[0].min.x, widthOf("Hello "), 0.5F);
  EXPECT_NEAR(areas[0].size.x, widthOf("Cancel"), 0.5F);
  EXPECT_NEAR(areas[0].min.y, 0.0F, 1e-3F);
  EXPECT_NEAR(areas[1].min.x, 0.0F, 1e-3F);
  EXPECT_NEAR(areas[1].min.y, m.lineHeight, 1e-3F);
  EXPECT_NEAR(areas[1].size.x, widthOf("Hel"), 0.5F);
  EXPECT_EQ(plum::textAreas(label).size(), 2U) << "all of it";
  EXPECT_TRUE(plum::textAreas(label, 3, 3).empty());
  EXPECT_TRUE(plum::textAreas(world.entity()).empty());
}

TEST_F(TextOffsetTest, APartAcrossAChangeOfDirectionHasSeveralAreas) {
  inter.setFallbacks({cache->load("fonts/NotoSansHebrew-Regular.ttf")});
  // "abc " and four Hebrew letters: from "c" to the second of them, which stand at the right end.
  const flecs::entity label = draw({.font = inter, .text = "abc \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", .size = 20});
  const std::vector<plum::TextArea> areas = plum::textAreas(label, 2, 8);
  ASSERT_EQ(areas.size(), 2U);
  EXPECT_NEAR(areas[0].min.x, widthOf("ab"), 0.5F);
  EXPECT_GT(areas[1].min.x, areas[0].min.x + areas[0].size.x);
  EXPECT_NEAR(areas[1].min.x + areas[1].size.x, widthOf(label.get<plum::TextVisual>().text), 0.5F);
}

TEST_F(TextOffsetTest, AnInteractiveTextIsHitWithoutALayout) {
  plum::registerInteractionComponents(world);
  const flecs::entity root = world.entity().set<Transform2D>({});
  const flecs::entity label = world.entity()
                                  .child_of(root)
                                  .set<Transform2D>({.position = {100, 100}, .rotation = std::numbers::pi_v<float> / 2, .scale = {2, 2}})
                                  .set<plum::TextVisual>({.font = inter, .text = "Hello Cancel\nHello", .size = 20})
                                  .add<plum::Interactive>();
  const auto pickAt = [&](glm::vec2 point) {
    plum::updateWorldTransforms(root);
    return plum::pick(root, point);
  };
  // Turned by a quarter, the text runs down from its pen, its second line to the left.
  const float length = 2.0F * widthOf("Hello Cancel");
  EXPECT_EQ(pickAt({110, 100 + (length * 0.9F)}), label);
  EXPECT_EQ(pickAt({60, 100 + (length * 0.9F)}), label) << "beside the second line, within the block";
  EXPECT_FALSE(pickAt({110, 105 + length}).is_valid());
  EXPECT_FALSE(pickAt({100 + (length * 0.9F), 95}).is_valid()) << "where it would be upright";
  EXPECT_EQ(pickAt({110, 100 + (length * 0.9F)}), plum::pickVisual(root, {110, 100 + (length * 0.9F)}));
  // Centered around its pen; right-to-left text ends there.
  label.set<Transform2D>({.position = {100, 100}}).set<plum::TextVisual>({.font = inter, .text = "Hello", .size = 20, .align = plum::TextAlign::Center});
  EXPECT_EQ(pickAt({100 - (widthOf("Hello") * 0.4F), 95}), label);
  EXPECT_FALSE(pickAt({100 + (widthOf("Hello") * 0.6F), 95}).is_valid());
  inter.setFallbacks({cache->load("fonts/NotoSansHebrew-Regular.ttf")});
  label.set<plum::TextVisual>({.font = inter, .text = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", .size = 20});
  EXPECT_EQ(pickAt({95, 95}), label);
  EXPECT_FALSE(pickAt({105, 95}).is_valid());
  // Without a font nothing is drawn.
  label.set<plum::TextVisual>({.text = "Hello"});
  EXPECT_FALSE(pickAt({105, 95}).is_valid());
}

TEST_F(LayoutTest, TextScrolledOutOfViewIsNotShapedOrDrawn) {
  plum::registerScrollComponents(world);
  const flecs::entity list = container({}, {.direction = LayoutDirection::Column});
  list.set<LayoutItem>({SizeRule::fixed(200), SizeRule::fixed(100)}).set<plum::ScrollContainer>({});
  for (int i = 0; i < 20; ++i) {
    item(list, {}).set<plum::TextVisual>({.text = "Hello " + std::to_string(i), .size = 20});
  }
  std::vector<std::string> drawn;
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const plum::Text& t) { drawn.emplace_back(t.utf8); });
  layout(list, {800, 600});
  plum::renderScene(list, renderer);
  // About 100 px of 24 px lines are visible, plus labels within an em of the edge.
  ASSERT_GE(drawn.size(), 5U);
  EXPECT_LE(drawn.size(), 6U);
  EXPECT_EQ(drawn.front(), "Hello 0");

  drawn.clear();
  list.ensure<plum::ScrollState>().offset.y = 240;  // ten lines down
  layout(list, {800, 600});
  plum::renderScene(list, renderer);
  ASSERT_FALSE(drawn.empty());
  EXPECT_LE(drawn.size(), 7U);
  for (const std::string& text : drawn) {
    const int index = std::stoi(text.substr(6));
    EXPECT_GE(index, 8) << text;
    EXPECT_LE(index, 15) << text;
  }
}

TEST_F(LayoutTest, StartAlignsRightToLeftTextRight) {
  font->setFallbacks({std::make_shared<plum::SlugFont>(plum::FontFace{kFonts / "NotoSansHebrew-Regular.ttf"})});
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  item(row, {SizeRule::fixed(200), SizeRule::fit()}).set<plum::TextVisual>(
      {.text = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", .size = 20});  // shalom; align Start
  std::vector<plum::Text> texts;
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const plum::Text& t) { texts.push_back(t); });
  layout(row, {800, 600});
  plum::renderScene(row, renderer);
  ASSERT_EQ(texts.size(), 1U);
  EXPECT_NEAR(texts[0].position.x + (font->shape(texts[0].utf8)->width * 20.0F), 200.0F, 1e-3F);
}

TEST_F(LayoutTest, WrappedRightToLeftLinesEndAtTheRightEdge) {
  font->setFallbacks({std::make_shared<plum::SlugFont>(plum::FontFace{kFonts / "NotoSansHebrew-Regular.ttf"})});
  const std::string word = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";  // shalom
  const float width = font->shape(word)->width * 20.0F;
  const flecs::entity column = container({}, {.direction = LayoutDirection::Column, .align = plum::LayoutAlign::Stretch});
  column.set<LayoutItem>({SizeRule::fixed(width * 1.5F), SizeRule::fit()});  // room for one word
  item(column, {}).set<plum::TextVisual>({.text = word + " " + word, .size = 20, .wrap = true});
  struct Line {
    std::string utf8;
    float x;
  };
  std::vector<Line> lines;
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const plum::Text& t) {
    lines.push_back({std::string{t.utf8}, t.position.x});
  });
  layout(column, {800, 600});
  plum::renderScene(column, renderer);
  ASSERT_EQ(lines.size(), 2U);
  for (const Line& line : lines) {
    // Where the first letter (the rightmost glyph) ends, as it is drawn: a space the line
    // broke at would stand left of the word and push it out.
    EXPECT_NEAR(line.x + (font->shape(line.utf8)->width * 20.0F), width * 1.5F, 1e-3F) << line.utf8.size();
  }
}

TEST_F(LayoutTest, LaidOutInteractiveItemsAreHitOnTheirRect) {
  plum::registerInteractionComponents(world);
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .gap = 10});
  fixed(row, 30, 20);
  const flecs::entity button = fixed(row, 50, 20).add<plum::Interactive>();
  layout(row, {200, 50});
  plum::updateWorldTransforms(row);
  EXPECT_EQ(plum::pick(row, {45, 10}), button);
  EXPECT_FALSE(plum::pick(row, {35, 10}).is_valid());  // in the gap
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
  const flecs::entity label = item(row, {}).set<plum::TextVisual>({.text = "Hello Cancel Hello", .size = 20});
  layout(row, {800, 600});
  const float text = plum::measureText(*font, "Hello Cancel Hello", 20).width;
  ASSERT_GT(text + 10.0F, 100.0F);
  EXPECT_FLOAT_EQ(size(row).x, text + 10.0F);
  label.ensure<plum::TextVisual>().text = "OK";
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(row).x, 100.0F);
  // With an explicit minimum the fixed size is kept (the content overflows).
  row.set<LayoutItem>({.width = SizeRule::fixed(100), .height = SizeRule::fit(), .minSize = {50, -1}});
  label.ensure<plum::TextVisual>().text = "Hello Cancel Hello";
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

// `shrink` is about the container's direction: across it the item is narrowed like any other, so a
// column that keeps its height in a scrolling page still follows the page's width.
TEST_F(LayoutTest, ShrinkZeroDoesNotKeepTheSizeAcross) {
  const flecs::entity page = container({}, {.direction = LayoutDirection::Column});
  page.set<LayoutItem>({SizeRule::fixed(100), SizeRule::fixed(30)});
  const LayoutItem small{.width = SizeRule::fixed(150), .height = SizeRule::fixed(40), .minSize = {0, 0}, .shrink = 0};
  const flecs::entity a = item(page, small);
  layout(page, {800, 600});
  EXPECT_EQ(size(a), (glm::vec2{100, 40}));
  page.set<LayoutContainer>({.direction = LayoutDirection::Row});  // the kept axis follows the direction
  layout(page, {800, 600});
  EXPECT_EQ(size(a), (glm::vec2{150, 30}));
}

TEST_F(LayoutTest, FixedSizesAndTextDoNotShrinkByDefault) {
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({SizeRule::fixed(60), SizeRule::fixed(50)});
  const flecs::entity a = fixed(row, 50, 10);
  const flecs::entity text = item(row, {}).set<plum::TextVisual>({.text = "Hello", .size = 20});
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(a).x, 50.0F);
  EXPECT_FLOAT_EQ(size(text).x,
                  plum::measureText(*font, "Hello", 20).width);  // overflows
}

TEST_F(LayoutTest, TextFieldsShrinkToTheirRow) {
  // The sandbox case: a label and a growing field whose placeholder is wider than the row.
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row, .gap = 10});
  row.set<LayoutItem>({SizeRule::fixed(200), SizeRule::fit()});
  fixed(row, 40, 10);
  const flecs::entity field = item(row, {SizeRule::grow(), SizeRule::fit()})
                                  .set<plum::TextField>({.textSize = 16, .placeholder = "Hello Cancel Hello Cancel Hello"});
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(field).x, 150.0F);
  // ...but not below one em plus padding.
  row.set<LayoutItem>({SizeRule::fixed(60), SizeRule::fit()});
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(field).x, 16.0F + 16.0F);
  // The row reports the narrowest its content can be: label + gap + one em + padding.
  EXPECT_FLOAT_EQ(row.get<plum::LayoutRect>().contentMin.x, 40.0F + 10.0F + 32.0F);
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
                                              .align = plum::LayoutAlign::Stretch});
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
  plum::registerScrollComponents(world);
  const flecs::entity row = container({}, {.direction = LayoutDirection::Row});
  row.set<LayoutItem>({SizeRule::fixed(200), SizeRule::fixed(50)});
  const flecs::entity strip = container(row, {.direction = LayoutDirection::Row});
  strip.set<plum::ScrollContainer>({.vertical = false, .horizontal = true});
  fixed(strip, 300, 20);
  layout(row, {800, 600});
  EXPECT_FLOAT_EQ(size(strip).x, 200.0F);
  EXPECT_EQ(strip.get<plum::ScrollState>().maxOffset(), glm::vec2(100, 0));
}

class HiDpiLayoutTest : public ::testing::Test {
 protected:
  void SetUp() override {
    plum::registerSceneComponents(world);
    plum::registerLayoutComponents(world);
  }
  flecs::world world;
  NiceMock<plum::testing_support::MockRenderer> renderer;
};

// Positions are rounded to physical pixels: at a content scale of 1.5 a logical position
// is a multiple of 1 / 1.5, not a whole number.
TEST_F(HiDpiLayoutTest, RoundsToPhysicalPixels) {
  ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(1.5F));
  const flecs::entity row = world.entity().set<Transform2D>({}).set<LayoutContainer>(
      {.direction = LayoutDirection::Row, .align = LayoutAlign::Center, .justify = LayoutJustify::Center});
  const flecs::entity a = world.entity().child_of(row).set<Transform2D>({})
      .set<LayoutItem>({SizeRule::fixed(33), SizeRule::fixed(11)});
  plum::updateLayout(row, {100, 50}, renderer);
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
  plum::updateLayout(row, {100, 50}, renderer);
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
  EXPECT_EQ(row.get<plum::LayoutRect>().contentMin.x, 5 + 60 + 5);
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
  const flecs::entity label = world.entity().child_of(row).set<plum::TextVisual>({.text = "Cancel", .size = 20});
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

namespace {

// --- Partial layouts: only what a change touches is laid out again ---

class PartialLayoutTest : public LayoutTest {
 protected:
  void SetUp() override {
    LayoutTest::SetUp();
    plum::registerScrollComponents(world);
    world.ensure<plum::LayoutCacheStats>().verify = false;
  }
  void update(flecs::entity root) {
    plum::detectLayoutChanges(world);
    plum::updateLayoutIfChanged(root, available, renderer);
  }
  // What the next update does.
  struct Work {
    std::uint64_t measured;
    std::uint64_t arranged;
  };
  Work work(flecs::entity root) {
    const plum::LayoutCacheStats before = world.get<plum::LayoutCacheStats>();
    update(root);
    const plum::LayoutCacheStats after = world.get<plum::LayoutCacheStats>();
    return {after.measured - before.measured, after.arranged - before.arranged};
  }
  flecs::entity text(flecs::entity parent, const char* content, bool wrap = false) {
    return world.entity().child_of(parent).set<plum::TextVisual>({.text = content, .wrap = wrap});
  }
  void verify() {
    world.ensure<plum::LayoutCacheStats>().verify = true;
    world.ensure<plum::LayoutCacheStats>().quiet = true;  // counted here, not for the process
  }
  std::uint64_t mismatches() { return world.get<plum::LayoutCacheStats>().mismatches; }

  glm::vec2 available{400, 300};
};

TEST_F(PartialLayoutTest, AChangeLaysOutItsAncestorsAndWhatGetsAnotherSize) {
  const flecs::entity root = container({}, {.direction = LayoutDirection::Column});
  std::vector<flecs::entity> rows;
  for (int i = 0; i < 20; ++i) {
    rows.push_back(container(root, {.direction = LayoutDirection::Row}, {SizeRule::grow(), SizeRule::fit()}));
    fixed(rows.back(), 10, 10);
    fixed(rows.back(), 20, 10);
  }
  const Work first = work(root);
  EXPECT_EQ(first.measured, 61U);
  EXPECT_EQ(first.arranged, 61U);
  const flecs::entity box = fixed(rows[3], 5, 10);
  (void)work(root);
  box.ensure<LayoutItem>().width = SizeRule::fixed(7);
  const Work narrow = work(root);
  EXPECT_EQ(narrow.measured, 3U);  // the box, its row, the root
  EXPECT_EQ(narrow.arranged, 3U);
  // A taller row moves the ones below it, but nothing inside them.
  box.ensure<LayoutItem>().height = SizeRule::fixed(30);
  const Work tall = work(root);
  EXPECT_EQ(tall.measured, 3U);
  EXPECT_EQ(tall.arranged, 3U);
  EXPECT_EQ(position(rows[4]).y, 60.0F);
  EXPECT_EQ(position(rows[19]).y, 210.0F);
  // Another width available: nothing to measure, every row gets another size.
  available.x = 300;
  const Work wide = work(root);
  EXPECT_EQ(wide.measured, 0U);
  EXPECT_EQ(wide.arranged, 21U);
  EXPECT_EQ(size(rows[19]).x, 300.0F);
}

TEST_F(PartialLayoutTest, WrappingTextElsewhereIsNotMeasuredAgain) {
  const flecs::entity root = container({}, {.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch});
  const flecs::entity label = text(root, "Hello");
  const flecs::entity side = container(root, {.align = LayoutAlign::Stretch}, {.width = SizeRule::fixed(60)});
  const flecs::entity paragraph = text(side, "Hello Hello Hello Hello", true);
  update(root);
  const glm::vec2 wrapped = size(paragraph);
  EXPECT_GT(wrapped.y, 2.0F * size(label).y);
  label.ensure<plum::TextVisual>().text = "OK";
  const Work changed = work(root);
  EXPECT_EQ(changed.measured, 2U);
  EXPECT_EQ(changed.arranged, 2U);
  EXPECT_EQ(size(paragraph), wrapped);
  // Its own width does change its lines.
  side.ensure<LayoutItem>().width = SizeRule::fixed(300);
  update(root);
  EXPECT_EQ(size(paragraph).y, size(label).y);
}

TEST_F(PartialLayoutTest, AContentScaleChangeRoundsEveryPositionAgain) {
  const flecs::entity root = container({}, {.direction = LayoutDirection::Row, .gap = 0.5F});
  const flecs::entity row = container(root, {.direction = LayoutDirection::Row});
  fixed(row, 10.5F, 10);
  const flecs::entity second = fixed(row, 10, 10);
  update(root);
  EXPECT_EQ(position(second).x, 11.0F);
  ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(2.0F));
  update(root);
  EXPECT_EQ(position(second).x, 10.5F);
}

TEST_F(PartialLayoutTest, TextWhoseFontCameLaterIsMeasuredThen) {
  const flecs::entity root = container({}, {.direction = LayoutDirection::Column});
  const flecs::entity label = text(container(root, {}), "Hello");
  const flecs::entity other = fixed(root, 10, 10);
  std::shared_ptr<plum::SlugFont> loaded;
  loaded.swap(font);
  update(root);
  EXPECT_EQ(size(label).x, 0.0F);
  font = loaded;
  other.ensure<LayoutItem>().width = SizeRule::fixed(20);  // a change somewhere else
  update(root);
  EXPECT_GT(size(label).x, 0.0F);
}

TEST_F(PartialLayoutTest, AByHandLayoutInBetweenIsNotTakenForTheKeptOne) {
  const flecs::entity root = container({}, {.direction = LayoutDirection::Column});
  const flecs::entity row = container(root, {}, {.width = SizeRule::grow()});
  const flecs::entity box = item(row, {SizeRule::grow(), SizeRule::fixed(10)});
  update(root);
  layout(root, {100, 100});
  EXPECT_EQ(size(box).x, 100.0F);
  plum::markLayoutDirty(root);
  update(root);
  EXPECT_EQ(size(box).x, 400.0F);
}

// The pass that only finds widths must not touch the scroll offset: there the wrapping text
// is one line high and the content seems to fit.
TEST_F(PartialLayoutTest, AListScrolledToTheEndOfWrappingTextStaysThere) {
  const flecs::entity root = container({}, {.align = LayoutAlign::Stretch}, {});
  root.set<LayoutItem>({SizeRule::fixed(60), SizeRule::fixed(40)}).set<plum::ScrollContainer>({});
  text(root, "Hello Hello Hello Hello Hello Hello", true);
  layout(root, available);
  const float end = root.get<plum::ScrollState>().maxOffset().y;
  ASSERT_GT(end, 20.0F);
  root.ensure<plum::ScrollState>().offset.y = end;
  layout(root, available);
  EXPECT_EQ(root.get<plum::ScrollState>().offset.y, end);
}

// Any mix of changes: every partial layout is compared with one from scratch, while the kept
// results live on through all steps.
TEST_F(PartialLayoutTest, RandomChangesGiveWhatAFullLayoutGives) {
  verify();
  const std::vector<const char*> words{"OK", "Hello", "Cancel Hello", "Hello OK Cancel Hello OK", "Hello Hello Hello Hello Cancel OK"};
  for (unsigned seed = 1; seed <= 12; ++seed) {
    std::mt19937 random{seed};
    const auto pick = [&](std::size_t n) { return static_cast<std::size_t>(random() % n); };
    const auto chance = [&](unsigned percent) { return random() % 100 < percent; };
    const auto rule = [&]() -> SizeRule {
      switch (pick(6)) {
        case 0: return SizeRule::fixed(static_cast<float>(5 + pick(120)));
        case 1: return SizeRule::percent(static_cast<float>(10 + pick(90)));
        case 2:
        case 3: return SizeRule::grow(static_cast<float>(1 + pick(3)));
        default: return SizeRule::fit();
      }
    };
    const auto rules = [&] {
      LayoutItem result{.width = rule(), .height = rule()};
      result.shrink = chance(20) ? 0.0F : 1.0F;
      result.pushToEnd = chance(10);
      if (chance(15)) {
        result.minSize = {static_cast<float>(pick(50)), -1.0F};
      }
      if (chance(15)) {
        result.maxSize = {60.0F + static_cast<float>(pick(100)), 40.0F + static_cast<float>(pick(100))};
      }
      if (chance(15)) {
        result.alignSelf = LayoutAlign::Stretch;
      }
      return result;
    };
    const auto arrangement = [&] {
      LayoutContainer result{.direction = chance(50) ? LayoutDirection::Row : LayoutDirection::Column};
      result.gap = static_cast<float>(pick(9)) * 0.5F;
      result.padding = glm::vec4{static_cast<float>(pick(5))};
      result.align = chance(40) ? LayoutAlign::Stretch : chance(50) ? LayoutAlign::Center : LayoutAlign::Start;
      result.justify = chance(20) ? LayoutJustify::SpaceBetween : LayoutJustify::Start;
      result.wrap = chance(25);
      if (chance(20)) {
        result.columns = {rule(), rule()};
      }
      return result;
    };
    const auto line = [&] {
      plum::Path path;
      path.moveTo({0, 0}).lineTo({static_cast<float>(pick(80)), static_cast<float>(pick(60))});
      return plum::PathVisual{.path = path, .stroke = plum::Stroke{.width = static_cast<float>(pick(5))}};
    };
    const flecs::entity root = container({}, {.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch});
    std::vector<flecs::entity> all{root};
    const auto grow = [&] {
      std::vector<flecs::entity> parents;
      for (const flecs::entity e : all) {
        if (e.has<LayoutContainer>()) {
          parents.push_back(e);
        }
      }
      const flecs::entity e = world.entity().child_of(parents[pick(parents.size())]).set<LayoutItem>(rules());
      if (chance(45)) {
        e.set<LayoutContainer>(arrangement());
        if (chance(20)) {
          e.set<plum::ScrollContainer>({});
        }
      } else if (chance(70)) {
        e.set<plum::TextVisual>({.text = words[pick(words.size())], .wrap = chance(50)});
      } else if (chance(50)) {
        e.set<plum::PathVisual>(line());
      }
      all.push_back(e);
    };
    for (int i = 0; i < 40; ++i) {
      grow();
    }
    available = {400, 300};
    update(root);
    for (int step = 0; step < 250; ++step) {
      for (std::size_t changes = 1 + pick(3); changes > 0; --changes) {
        const flecs::entity e = all[pick(all.size())];
        switch (pick(13)) {
          case 11:
            if (e.has<plum::PathVisual>()) {
              chance(80) ? e.set<plum::PathVisual>(line()) : e.remove<plum::PathVisual>();
            }
            break;
          case 0:
            grow();
            break;
          case 1:
            if (e != root) {
              e.set<LayoutItem>(rules());
            }
            break;
          case 2:
            if (e.has<LayoutContainer>()) {
              e.set<LayoutContainer>(arrangement());
            }
            break;
          case 3:
          case 4:
            if (e.has<plum::TextVisual>()) {
              e.ensure<plum::TextVisual>().text = words[pick(words.size())];
            }
            break;
          case 5:
            if (e.has<plum::TextVisual>()) {
              e.ensure<plum::TextVisual>().wrap = chance(50);
            }
            break;
          case 6:
            if (e != root) {
              e.has<plum::Hidden>() ? e.remove<plum::Hidden>() : e.add<plum::Hidden>();
            }
            break;
          case 7:
            if (e != root) {
              e.has<plum::Floating>() ? e.remove<plum::Floating>() : e.add<plum::Floating>();
            }
            break;
          case 8:
            if (plum::ScrollState* scroll = e.try_get_mut<plum::ScrollState>()) {
              scroll->offset.y = static_cast<float>(pick(100));
            }
            break;
          case 9:
            available = {150.0F + static_cast<float>(pick(400)), 100.0F + static_cast<float>(pick(400))};
            break;
          case 10:
            if (e != root) {  // elsewhere, unless that is inside itself
              const flecs::entity to = all[pick(all.size())];
              bool inside = !to.has<LayoutContainer>();
              for (flecs::entity up = to; up.is_valid(); up = up.parent()) {
                inside = inside || up == e;
              }
              if (!inside) {
                e.child_of(to);
              }
            }
            break;
          default:
            if (e != root && all.size() > 30) {
              e.destruct();
              std::erase_if(all, [](flecs::entity each) { return !each.is_alive(); });
            }
            break;
        }
      }
      update(root);
      ASSERT_EQ(mismatches(), 0U) << "seed " << seed << ", step " << step;
    }
    root.destruct();
  }
}

}  // namespace
