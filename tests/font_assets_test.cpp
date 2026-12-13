#include <gtest/gtest.h>

#include <optional>
#include <vector>

#include "engine/assets/font_cache.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/text_field.hpp"
#include "mocks.hpp"

namespace {

using ::testing::_;
using ::testing::NiceMock;

fruit::Component<engine::IFontCache> getFonts(engine::IRenderer* renderer, engine::AssetConfig* config) {
  return fruit::createComponent().bindInstance(*renderer).bindInstance(*config).install(
      engine::getFontCacheComponent);
}

class FontAssetsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, addFont(_)).WillByDefault([this](std::shared_ptr<engine::SlugFont>) {
      return nextId++;
    });
    ON_CALL(renderer, removeFont(_)).WillByDefault([this](engine::FontId id) {
      removed.push_back(id);
      return true;
    });
    injector.emplace(getFonts, rendererInterface, &config);
    cache = injector->get<engine::IFontCache*>();
    engine::registerSceneComponents(*world);
    engine::registerTextFieldComponents(*world, nullptr);
  }
  void TearDown() override { world.reset(); }  // before the cache: entities hold handles

  NiceMock<engine::testing_support::MockRenderer> renderer;
  engine::IRenderer* rendererInterface = &renderer;
  engine::AssetConfig config{ENGINE_TEST_ASSETS_DIR};
  std::optional<fruit::Injector<engine::IFontCache>> injector;
  engine::IFontCache* cache{};
  engine::FontId nextId{10};
  std::vector<engine::FontId> removed;
  std::optional<flecs::world> world{std::in_place};
};

TEST_F(FontAssetsTest, TextLoadsItsFontByPathAndSharesIt) {
  engine::registerFontAssets(*world, *cache);
  const flecs::entity a = world->entity().set<engine::TextVisual>({.fontPath = "fonts/Inter-Regular.ttf", .text = "a"});
  const flecs::entity b = world->entity().set<engine::TextVisual>({.fontPath = "fonts/Inter-Regular.ttf", .text = "b"});
  EXPECT_EQ(a.get<engine::TextVisual>().font.id(), 10);
  EXPECT_EQ(a.get<engine::TextVisual>().font, b.get<engine::TextVisual>().font);
  a.destruct();
  EXPECT_TRUE(removed.empty());
  b.destruct();  // the last user releases the font
  EXPECT_EQ(removed, std::vector<engine::FontId>{10});
}

TEST_F(FontAssetsTest, TextWithoutAFontUsesTheDefault) {
  engine::registerFontAssets(*world, *cache, "fonts/Inter-Regular.ttf");
  const flecs::entity e = world->entity().set<engine::TextVisual>({.text = "hello"});
  EXPECT_EQ(e.get<engine::TextVisual>().font.id(), 10);
  // A font given directly is kept.
  const engine::FontHandle other = cache->load("fonts/Inter-Regular.otf");
  const flecs::entity f = world->entity().set<engine::TextVisual>({.font = other, .text = "x"});
  EXPECT_EQ(f.get<engine::TextVisual>().font, other);
}

TEST_F(FontAssetsTest, ChangingThePathReleasesTheOldFont) {
  engine::registerFontAssets(*world, *cache);
  const flecs::entity e = world->entity().set<engine::TextVisual>({.fontPath = "fonts/Inter-Regular.ttf"});
  e.set<engine::TextVisual>({.fontPath = "fonts/Inter-Regular.otf"});
  EXPECT_EQ(removed, std::vector<engine::FontId>{10});
  EXPECT_EQ(e.get<engine::TextVisual>().font.id(), 11);
}

TEST_F(FontAssetsTest, MissingFontsLeaveTheHandleEmpty) {
  engine::registerFontAssets(*world, *cache);
  const flecs::entity e = world->entity().set<engine::TextVisual>({.fontPath = "fonts/missing.ttf"});
  EXPECT_FALSE(e.get<engine::TextVisual>().font);
  EXPECT_EQ(e.get<engine::TextVisual>().font.id(), engine::kNoFont);
}

TEST_F(FontAssetsTest, TextFieldsResolveFontsToo) {
  engine::registerFontAssets(*world, *cache, "fonts/Inter-Regular.ttf");
  const flecs::entity byDefault = world->entity().set<engine::TextField>({});
  const flecs::entity byPath = world->entity().set<engine::TextField>({.fontPath = "fonts/Inter-Regular.otf"});
  EXPECT_EQ(byDefault.get<engine::TextField>().font.id(), 10);
  EXPECT_EQ(byPath.get<engine::TextField>().font.id(), 11);
}

}  // namespace
