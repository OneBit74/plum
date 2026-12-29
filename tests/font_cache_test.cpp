// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <algorithm>

#include <optional>
#include <vector>

#include "plum/assets/font_cache.hpp"
#include "ids.hpp"
#include "mocks.hpp"
#include "test_paths.hpp"

namespace {

using plum::FontHandle;
using ::testing::_;
using ::testing::NiceMock;

fruit::Component<plum::IFontCache> getTestFontCacheComponent(plum::IRenderer* renderer,
                                                               plum::AssetConfig* config) {
  return fruit::createComponent()
      .bindInstance(*renderer)
      .bindInstance(*config)
      .install(plum::getFontCacheComponent);
}

class FontCacheTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, addFont(_)).WillByDefault([this](const std::shared_ptr<plum::SlugFont>&) {
      ++added;
      return plum::testing_support::take(nextId);
    });
    ON_CALL(renderer, removeFont(_)).WillByDefault([this](plum::FontId id) {
      removed.push_back(id);
      return true;
    });
    injector.emplace(getTestFontCacheComponent, rendererInterface, &config);
    cache = injector->get<plum::IFontCache*>();
  }

  NiceMock<plum::testing_support::MockRenderer> renderer;
  plum::IRenderer* rendererInterface = &renderer;
  plum::AssetConfig config{plum::testing_support::testAssets()};
  std::optional<fruit::Injector<plum::IFontCache>> injector;
  plum::IFontCache* cache{};
  plum::FontId nextId{3};
  int added{0};
  std::vector<plum::FontId> removed;
};

TEST_F(FontCacheTest, LoadsAFontOnceAndSharesIt) {
  const FontHandle a = cache->load("fonts/Inter-Regular.ttf");
  const FontHandle b = cache->load("fonts/../fonts/Inter-Regular.ttf");
  EXPECT_EQ(added, 1);
  EXPECT_EQ(a, b);
  EXPECT_EQ(a.id(), plum::FontId{3});
  ASSERT_NE(a.font(), nullptr);
  EXPECT_NE(a.font()->data().find(U'A'), nullptr);  // starts with printable ASCII
  EXPECT_EQ(cache->loadedCount(), 1U);
}

TEST_F(FontCacheTest, FallbacksStayLoadedWithTheirFont) {
  std::optional<FontHandle> inter = cache->load("fonts/Inter-Regular.ttf");
  std::optional<FontHandle> hebrew = cache->load("fonts/NotoSansHebrew-Regular.ttf");
  const plum::FontId hebrewId = hebrew->id();
  inter->setFallbacks({*hebrew, *inter});  // a font is never its own fallback
  ASSERT_EQ(inter->font()->fallbacks().size(), 1U);
  EXPECT_EQ(inter->font()->fallbacks()[0], hebrew->font());
  hebrew.reset();                          // the fallback chain still holds it
  EXPECT_EQ(cache->loadedCount(), 2U);
  EXPECT_TRUE(removed.empty());
  inter.reset();                           // both go
  EXPECT_EQ(cache->loadedCount(), 0U);
  EXPECT_NE(std::find(removed.begin(), removed.end(), hebrewId), removed.end());
}

TEST_F(FontCacheTest, RemovesTheFontWhenTheLastHandleGoes) {
  std::optional<FontHandle> first = cache->load("fonts/Inter-Regular.ttf");
  std::optional<FontHandle> second = first;
  first.reset();
  EXPECT_TRUE(removed.empty());
  second.reset();
  EXPECT_EQ(removed, std::vector<plum::FontId>{plum::FontId{3}});
  EXPECT_EQ(cache->loadedCount(), 0U);
  EXPECT_EQ(cache->load("fonts/Inter-Regular.ttf").id(), plum::FontId{4});  // loads again
}

TEST_F(FontCacheTest, MissingFilesGiveAnEmptyHandle) {
  const FontHandle missing = cache->load("fonts/missing.ttf");
  EXPECT_FALSE(missing);
  EXPECT_EQ(missing.id(), plum::kNoFont);
  EXPECT_EQ(missing.font(), nullptr);
  EXPECT_EQ(added, 0);
  EXPECT_EQ(cache->loadedCount(), 0U);
}

TEST_F(FontCacheTest, HandlesOutlivingTheCacheDoNotTouchTheRenderer) {
  std::optional<FontHandle> handle = cache->load("fonts/Inter-Regular.ttf");
  injector.reset();
  handle.reset();
  EXPECT_TRUE(removed.empty());
}

}  // namespace
