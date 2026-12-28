// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <optional>
#include <vector>

#include "plum/assets/font_cache.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/text_field.hpp"
#include "ids.hpp"
#include "mocks.hpp"
#include "test_paths.hpp"

namespace {

using ::testing::_;
using ::testing::NiceMock;

fruit::Component<plum::IFontCache> getFonts(plum::IRenderer* renderer, plum::AssetConfig* config) {
  return fruit::createComponent().bindInstance(*renderer).bindInstance(*config).install(
      plum::getFontCacheComponent);
}

class FontAssetsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, addFont(_)).WillByDefault([this](const std::shared_ptr<plum::SlugFont>&) {
      return plum::testing_support::take(nextId);
    });
    ON_CALL(renderer, removeFont(_)).WillByDefault([this](plum::FontId id) {
      removed.push_back(id);
      return true;
    });
    injector.emplace(getFonts, rendererInterface, &config);
    cache = injector->get<plum::IFontCache*>();
    plum::registerSceneComponents(*world);
    plum::registerTextFieldComponents(*world, nullptr);
  }
  void TearDown() override { world.reset(); }  // before the cache: entities hold handles

  NiceMock<plum::testing_support::MockRenderer> renderer;
  plum::IRenderer* rendererInterface = &renderer;
  plum::AssetConfig config{plum::testing_support::testAssets()};
  std::optional<fruit::Injector<plum::IFontCache>> injector;
  plum::IFontCache* cache{};
  plum::FontId nextId{10};
  std::vector<plum::FontId> removed;
  std::optional<flecs::world> world{std::in_place};
};

TEST_F(FontAssetsTest, TextLoadsItsFontByPathAndSharesIt) {
  plum::registerFontAssets(*world, *cache);
  const flecs::entity a = world->entity().set<plum::TextVisual>({.fontPath = "fonts/Inter-Regular.ttf", .text = "a"});
  const flecs::entity b = world->entity().set<plum::TextVisual>({.fontPath = "fonts/Inter-Regular.ttf", .text = "b"});
  EXPECT_EQ(a.get<plum::TextVisual>().font.id(), plum::FontId{10});
  EXPECT_EQ(a.get<plum::TextVisual>().font, b.get<plum::TextVisual>().font);
  a.destruct();
  EXPECT_TRUE(removed.empty());
  b.destruct();  // the last user releases the font
  EXPECT_EQ(removed, std::vector<plum::FontId>{plum::FontId{10}});
}

TEST_F(FontAssetsTest, TextWithoutAFontUsesTheDefault) {
  plum::registerFontAssets(*world, *cache, "fonts/Inter-Regular.ttf");
  const flecs::entity e = world->entity().set<plum::TextVisual>({.text = "hello"});
  EXPECT_EQ(e.get<plum::TextVisual>().font.id(), plum::FontId{10});
  // A font given directly is kept.
  const plum::FontHandle other = cache->load("fonts/Inter-Regular.otf");
  const flecs::entity f = world->entity().set<plum::TextVisual>({.font = other, .text = "x"});
  EXPECT_EQ(f.get<plum::TextVisual>().font, other);
}

TEST_F(FontAssetsTest, ChangingThePathReleasesTheOldFont) {
  plum::registerFontAssets(*world, *cache);
  const flecs::entity e = world->entity().set<plum::TextVisual>({.fontPath = "fonts/Inter-Regular.ttf"});
  e.set<plum::TextVisual>({.fontPath = "fonts/Inter-Regular.otf"});
  EXPECT_EQ(removed, std::vector<plum::FontId>{plum::FontId{10}});
  EXPECT_EQ(e.get<plum::TextVisual>().font.id(), plum::FontId{11});
}

TEST_F(FontAssetsTest, MissingFontsLeaveTheHandleEmpty) {
  plum::registerFontAssets(*world, *cache);
  const flecs::entity e = world->entity().set<plum::TextVisual>({.fontPath = "fonts/missing.ttf"});
  EXPECT_FALSE(e.get<plum::TextVisual>().font);
  EXPECT_EQ(e.get<plum::TextVisual>().font.id(), plum::kNoFont);
}

TEST_F(FontAssetsTest, TextFieldsResolveFontsToo) {
  plum::registerFontAssets(*world, *cache, "fonts/Inter-Regular.ttf");
  const flecs::entity byDefault = world->entity().set<plum::TextField>({});
  const flecs::entity byPath = world->entity().set<plum::TextField>({.fontPath = "fonts/Inter-Regular.otf"});
  EXPECT_EQ(byDefault.get<plum::TextField>().font.id(), plum::FontId{10});
  EXPECT_EQ(byPath.get<plum::TextField>().font.id(), plum::FontId{11});
}

}  // namespace
