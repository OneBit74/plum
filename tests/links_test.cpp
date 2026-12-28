// SPDX-License-Identifier: MPL-2.0
// Links: entities (Link) and parts of a text (TextSpan::url), by pointer, keyboard and for
// screen readers.
#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

#include "plum/assets/font_cache.hpp"
#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/links.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"
#include "test_paths.hpp"

namespace {

using namespace plum;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

fruit::Component<IFontCache> getFonts(IRenderer* renderer, AssetConfig* config) {
  return fruit::createComponent().bindInstance(*renderer).bindInstance(*config).install(getFontCacheComponent);
}

struct FakeOpener : IUrlOpener {
  bool open(std::string_view url) override {
    opened.emplace_back(url);
    return true;
  }
  std::vector<std::string> opened;
};

class LinksTest : public testing_support::UiFixture {
 protected:
  LinksTest() {
    ON_CALL(renderer, addFont(_)).WillByDefault([this](std::shared_ptr<SlugFont> font) {
      loaded.push_back(std::move(font));
      return static_cast<FontId>(loaded.size());
    });
    ON_CALL(renderer, font(_)).WillByDefault([this](FontId id) {
      const auto index = static_cast<std::size_t>(id);
      return index >= 1 && index <= loaded.size() ? loaded[index - 1] : nullptr;
    });
    fonts = std::make_unique<fruit::Injector<IFontCache>>(getFonts, static_cast<IRenderer*>(&renderer), &config);
    registerFontAssets(world, *fonts->get<IFontCache*>(), "fonts/Inter-Regular.ttf");
    ui.setUrlOpener(&opener);
  }
  ~LinksTest() override {
    root.destruct();  // its fonts, before the cache
    world.remove_all<TextVisual>();
    registerFontAssets(world, *fonts->get<IFontCache*>(), "");
  }
  // "See the guide or the source.", with links on "guide" and "source".
  flecs::entity paragraph(Transform2D at = {}) {
    return spawn(root, at, TextVisual{.text = "See the guide or the source.", .size = 20, .spans = {linkSpan(8, 13, "https://a.example"), linkSpan(21, 27, "https://b.example")}});
  }
  static std::vector<flecs::entity> parts(flecs::entity text) {
    std::vector<flecs::entity> found;
    text.children([&](flecs::entity child) {
      if (child.has<Link>()) {
        found.push_back(child);
      }
    });
    return found;
  }
  static glm::vec2 middle(flecs::entity part) {
    return transformPoint(part.get<WorldTransform2D>().matrix, part.get<BoxVisual>().size * 0.5F);
  }

  std::vector<std::shared_ptr<SlugFont>> loaded;
  AssetConfig config{plum::testing_support::testAssets()};
  std::unique_ptr<fruit::Injector<IFontCache>> fonts;
  FakeOpener opener;
};

TEST_F(LinksTest, AClickOnALinkEntityOpensItsAddress) {
  spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {40, 20}}, Link{"https://a.example"});
  frame({.position = {100, 100}});
  EXPECT_EQ(ui.pointerShape(), PointerShape::Hand);
  click({100, 100});
  EXPECT_THAT(opener.opened, ElementsAre("https://a.example"));
  click({300, 300});
  EXPECT_EQ(opener.opened.size(), 1U);
}

TEST_F(LinksTest, WordsOfATextAreLinksOfTheirOwn) {
  const flecs::entity text = paragraph({.position = {50, 100}});
  frame();
  ASSERT_EQ(parts(text).size(), 2U);
  EXPECT_EQ(textOffsetAt(text, middle(parts(text)[0])), 10U) << "the i of guide";
  click(middle(parts(text)[1]));
  EXPECT_THAT(opener.opened, ElementsAre("https://b.example"));
  frame({.position = middle(parts(text)[0])});
  EXPECT_EQ(ui.pointerShape(), PointerShape::Hand);
  frame({.position = glm::vec2{52, 95}});  // "See"
  EXPECT_EQ(ui.pointerShape(), PointerShape::Arrow);
}

TEST_F(LinksTest, LinksOfATurnedAndScaledTextAreWhereTheirWordsAre) {
  const flecs::entity text = paragraph({.position = {300, 100}, .rotation = std::numbers::pi_v<float> / 2, .scale = {1.5F, 1.5F}});
  frame();
  const glm::vec2 at = middle(parts(text)[1]);
  EXPECT_GT(at.y, 250.0F);  // the text runs down
  EXPECT_NEAR(at.x, 300.0F, 20.0F);
  click(at);
  EXPECT_THAT(opener.opened, ElementsAre("https://b.example"));
}

TEST_F(LinksTest, AWrappedLinkIsOneTabStopAndCanBeClickedOnEachLine) {
  const flecs::entity column = spawn(root, LayoutContainer{.align = LayoutAlign::Stretch}, LayoutItem{SizeRule::fixed(80), SizeRule::fit()});
  const flecs::entity text = spawn(column, LayoutItem{}, TextVisual{.text = "one two three four five", .size = 20, .wrap = true, .spans = {linkSpan(4, 18, "https://a.example")}});
  frame();
  frame();
  const std::vector<flecs::entity> pieces = parts(text);
  ASSERT_GE(pieces.size(), 2U);
  EXPECT_NE(middle(pieces.front()).y, middle(pieces.back()).y);
  click(middle(pieces.back()));
  EXPECT_THAT(opener.opened, ElementsAre("https://a.example"));
  EXPECT_EQ(std::ranges::count_if(pieces, [](flecs::entity e) { return !e.has<OutOfTabOrder>(); }), 1);
}

// A text at the right edge that gets longer stands in its place at once, with its links, and is
// uncovered from the left (LayoutTransition).
TEST_F(LinksTest, LinksOfATextOnTheWayToItsSizeAreWhereItsWordsAreSeen) {
  const flecs::entity bar = spawn(root, Transform2D{.position = {100, 100}, .rotation = 0.5F}, LayoutContainer{.direction = LayoutDirection::Row},
                                  LayoutItem{.width = SizeRule::fixed(300)}, LayoutTransition{.seconds = 1.0F, .ease = ease::linear});
  spawn(bar, LayoutItem{.width = SizeRule::grow()});
  const flecs::entity text = spawn(bar, TextVisual{.text = "none", .size = 20});
  uiSeconds = 0.0F;
  frame();
  text.set<TextVisual>({.text = "guide and source", .size = 20, .spans = {linkSpan(0, 5, "https://a.example"), linkSpan(10, 16, "https://b.example")}});
  uiSeconds = 1.0F;
  frame();
  uiSeconds = 1.4F;
  frame();
  ASSERT_EQ(parts(text).size(), 2U);
  const glm::vec2 guide = middle(parts(text)[0]);
  const glm::vec2 source = middle(parts(text)[1]);
  EXPECT_EQ(textOffsetAt(text, source), 12U) << "the u of source";
  click(guide);  // not uncovered yet
  EXPECT_THAT(opener.opened, IsEmpty());
  click(source);
  EXPECT_THAT(opener.opened, ElementsAre("https://b.example"));
  uiSeconds = 3.0F;
  frame();
  EXPECT_NEAR(glm::distance(middle(parts(text)[0]), guide), 0.0F, 0.02F);  // it did not move
  click(guide);
  EXPECT_EQ(opener.opened.size(), 2U);
}

TEST_F(LinksTest, ScreenReadersHearTheTextAndItsLinks) {
  const flecs::entity text = paragraph({.position = {50, 100}});
  const flecs::entity button = makeButton(root, "Manual").set<Link>({"https://c.example"});
  frame();
  const std::vector<AccessNode> nodes = buildAccessTree(root, 1.0F, {});
  const auto node = [&](flecs::entity e) { return *std::ranges::find(nodes, e.id(), &AccessNode::id); };
  EXPECT_EQ(describeAccessNode(node(text)), "Label \"See the guide or the source.\"");
  EXPECT_THAT(node(text).children, ElementsAre(parts(text)[0].id(), parts(text)[1].id()));
  EXPECT_EQ(describeAccessNode(node(parts(text)[0])), "Link \"guide\"");
  EXPECT_EQ(describeAccessNode(node(button)), "Link \"Manual\"");
}

TEST_F(LinksTest, TabGoesFromLinkToLinkAndEnterOpens) {
  const flecs::entity text = paragraph({.position = {50, 100}});
  frame();
  press(Key::Tab);
  EXPECT_TRUE(parts(text)[0].has<Focused>());
  press(Key::Tab);
  EXPECT_TRUE(parts(text)[1].has<Focused>());
  press(Key::Enter);
  EXPECT_THAT(opener.opened, ElementsAre("https://b.example"));
}

TEST_F(LinksTest, AHandlerAroundTheLinkCanTakeIt) {
  const flecs::entity text = paragraph({.position = {50, 100}});
  std::vector<std::string> seen;
  root.observe<LinkOpened>([&](LinkOpened& event) {
    seen.push_back(event.url);
    event.handled = event.url == "https://a.example";
  });
  frame();
  click(middle(parts(text)[0]));
  EXPECT_THAT(opener.opened, IsEmpty());
  click(middle(parts(text)[1]));
  EXPECT_THAT(opener.opened, ElementsAre("https://b.example"));
  EXPECT_THAT(seen, ElementsAre("https://a.example", "https://b.example"));
}

TEST_F(LinksTest, AHandledClickDoesNotOpen) {
  const flecs::entity link = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {40, 20}}, Link{"https://a.example"});
  link.observe<Click>([](Click& event) { event.handled = true; });
  frame();
  click({100, 100});
  EXPECT_THAT(opener.opened, IsEmpty());
}

TEST_F(LinksTest, AClickOnSomethingInsideALinkOpensIt) {
  const flecs::entity link = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{.size = {80, 40}}, Link{"https://a.example"});
  spawn(link, Transform2D{}, BoxVisual{.size = {10, 10}}, Interactive{});
  frame();
  click({100, 100});
  EXPECT_THAT(opener.opened, ElementsAre("https://a.example"));
}

TEST_F(LinksTest, WithoutItsTextALinkIsGone) {
  const flecs::entity text = paragraph({.position = {50, 100}});
  frame();
  text.remove<TextVisual>();
  frame();
  EXPECT_THAT(parts(text), IsEmpty());
}

TEST_F(LinksTest, AHandlerMayDeleteTheText) {
  const flecs::entity text = paragraph({.position = {50, 100}});
  root.observe<LinkOpened>([text](LinkOpened& event) {
    event.handled = true;
    text.destruct();
  });
  frame();
  click(middle(parts(text)[0]));
  EXPECT_FALSE(text.is_alive());
  frame();
}

TEST_F(LinksTest, PartsFollowTheTextAndGoWithItsLinks) {
  const flecs::entity text = paragraph({.position = {50, 100}});
  frame();
  const flecs::entity first = parts(text)[0];
  press(Key::Tab);
  const float before = middle(first).x;
  text.ensure<Transform2D>().position.x = 90.0F;
  text.modified<Transform2D>();
  frame();
  EXPECT_TRUE(first.is_alive());
  EXPECT_TRUE(first.has<Focused>());
  EXPECT_FLOAT_EQ(middle(first).x, before + 40.0F);
  text.ensure<TextVisual>().spans.pop_back();
  text.modified<TextVisual>();
  frame();
  EXPECT_THAT(parts(text), ElementsAre(first));
  text.ensure<TextVisual>().spans.clear();
  text.modified<TextVisual>();
  frame();
  EXPECT_THAT(parts(text), IsEmpty());
}

}  // namespace
