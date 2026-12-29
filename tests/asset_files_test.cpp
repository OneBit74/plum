// SPDX-License-Identifier: MPL-2.0
// Images and fonts that change on the disk while the program runs: the caches read them again
// (IImageCache::reload, IFontCache::reload), and dev::watchAssets sees them change
// (plum/dev/asset_files.hpp).
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/core/message.hpp"
#include "plum/dev/asset_files.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "ids.hpp"
#include "mocks.hpp"
#include "test_paths.hpp"

namespace {

using namespace plum;
namespace fs = std::filesystem;
using ::testing::_;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::NiceMock;
using ::testing::Not;
using ::testing::Return;
using ::testing::UnorderedElementsAre;

fruit::Component<IImageCache, IFontCache> getCaches(IRenderer* renderer, AssetConfig* config) {
  return fruit::createComponent()
      .bindInstance(*renderer)
      .bindInstance(*config)
      .install(getImageCacheComponent)
      .install(getFontCacheComponent);
}

struct AssetFilesTest : ::testing::Test {
  AssetFilesTest() {
    folder = fs::path{::testing::TempDir()} /
             (std::string{"plum_files_"} + ::testing::UnitTest::GetInstance()->current_test_info()->name() +
              std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(folder / "images");
    fs::create_directories(folder / "fonts");
    put("images/pixels-4x2.png", "images/a.png");
    put("fonts/Inter-Regular.ttf", "fonts/text.ttf");
    ON_CALL(renderer, contentScale()).WillByDefault([this] { return scale; });
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{400, 300}));
    ON_CALL(renderer, addImage(_)).WillByDefault([this](const ImageData& image) {
      if (image.width == rejectedWidth || imagesLeft-- == 0) {
        throw std::invalid_argument{"too large"};
      }
      liveImages[testing_support::next(lastImage)] = {image.width, image.height};
      return lastImage;
    });
    ON_CALL(renderer, removeImage(_)).WillByDefault([this](ImageId id) { return liveImages.erase(id) > 0; });
    ON_CALL(renderer, addFont(_)).WillByDefault([this](std::shared_ptr<SlugFont> font) {
      liveFonts[testing_support::next(lastFont)] = std::move(font);
      return lastFont;
    });
    ON_CALL(renderer, removeFont(_)).WillByDefault([this](FontId id) { return liveFonts.erase(id) > 0; });
    ON_CALL(renderer, font(_)).WillByDefault([this](FontId id) {
      const auto found = liveFonts.find(id);
      return found != liveFonts.end() ? found->second : nullptr;
    });
    config = {.root = folder, .imagesInBackground = false};
    injector = std::make_unique<fruit::Injector<IImageCache, IFontCache>>(getCaches, static_cast<IRenderer*>(&renderer), &config);
    images = injector->get<IImageCache*>();
    fonts = injector->get<IFontCache*>();
  }
  ~AssetFilesTest() override {
    injector.reset();
    fs::remove_all(folder);
  }
  AssetFilesTest(const AssetFilesTest&) = delete;
  AssetFilesTest& operator=(const AssetFilesTest&) = delete;

  // A test asset under another name.
  // In one step, as many editors save: a watcher that looks between the copy and its new time
  // would see two changes.
  void put(const std::string& asset, const std::string& as) const {
    const fs::path copy = folder / (as + ".new");
    fs::copy_file(plum::testing_support::testAssets() / asset, copy, fs::copy_options::overwrite_existing);
    // Copies made quickly one after the other can have equal times.
    fs::last_write_time(copy, fs::file_time_type::clock::now());
    fs::rename(copy, folder / as);
  }
  void write(const std::string& as, std::string_view text) const {
    std::ofstream{folder / as, std::ios::binary | std::ios::trunc} << text;
  }

  fs::path folder;
  AssetConfig config;
  NiceMock<testing_support::MockRenderer> renderer;
  float scale{1.0F};
  std::uint32_t rejectedWidth{0};
  int imagesLeft{-1};  // how many more the renderer takes (below 0: all)
  ImageId lastImage{0};
  FontId lastFont{0};
  std::map<ImageId, glm::uvec2> liveImages;
  std::map<FontId, std::shared_ptr<SlugFont>> liveFonts;
  std::unique_ptr<fruit::Injector<IImageCache, IFontCache>> injector;
  IImageCache* images{};
  IFontCache* fonts{};
};

// --- The caches -----------------------------------------------------------------------------------

TEST_F(AssetFilesTest, AnImageReadAgainHasANewIdAndSizeInEveryHandle) {
  const ImageHandle a = images->load("images/a.png");
  ImageHandle b;
  b = a;
  const ImageId before = a.id();
  put("images/icon-128.png", "images/a.png");
  EXPECT_TRUE(images->reload("images/a.png"));
  EXPECT_NE(a.id(), before) << "or a frame with the new pixels looks like the last one";
  EXPECT_EQ(a.id(), b.id());
  EXPECT_EQ(b.size(), glm::uvec2(128, 128));
  EXPECT_THAT(liveImages, ElementsAre(::testing::Pair(a.id(), glm::uvec2(128, 128))));
  EXPECT_EQ(images->loadedCount(), 1U);
}

TEST_F(AssetFilesTest, AnImageThatCannotBeReadAgainStays) {
  const ImageHandle a = images->load("images/a.png");
  const ImageId before = a.id();
  write("images/a.png", "\x89PNG half of i");
  EXPECT_ANY_THROW((void)images->reload("images/a.png"));
  fs::remove(folder / "images/a.png");
  EXPECT_ANY_THROW((void)images->reload("images/a.png"));
  put("images/icon-128.png", "images/a.png");
  rejectedWidth = 128;
  EXPECT_ANY_THROW((void)images->reload("images/a.png")) << "the renderer does not take it";
  EXPECT_EQ(a.id(), before);
  EXPECT_EQ(a.size(), glm::uvec2(4, 2));
  EXPECT_EQ(images->load("images/a.png"), a);
}

TEST_F(AssetFilesTest, AFileSharedByTwoImagesIsReadAgainForBothOrNeither) {
  put("images/density.png", "images/a.png");
  put("images/density@2x.png", "images/a@2x.png");
  const ImageHandle ordinary = images->load("images/a.png");
  const ImageHandle fine = images->load("images/a@2x.png");
  const ImageId first = ordinary.id(2.0F);
  const ImageId second = fine.id(2.0F);
  ASSERT_NE(first, second);
  const std::map<ImageId, glm::uvec2> before = liveImages;
  put("images/icon-128.png", "images/a@2x.png");
  imagesLeft = 1;
  EXPECT_ANY_THROW((void)images->reload("images/a@2x.png"));
  EXPECT_EQ(liveImages, before) << "the one that was added is removed again";
  EXPECT_EQ(ordinary.id(2.0F), first);
  EXPECT_EQ(fine.id(2.0F), second);
  imagesLeft = -1;
  EXPECT_TRUE(images->reload("images/a@2x.png"));
  EXPECT_EQ(liveImages.at(ordinary.id(2.0F)), glm::uvec2(128, 128));
  EXPECT_EQ(liveImages.at(fine.id(2.0F)), glm::uvec2(128, 128));
  EXPECT_EQ(liveImages.size(), before.size());
}

TEST_F(AssetFilesTest, WhatNobodyHoldsIsNotRead) {
  EXPECT_FALSE(images->reload("images/a.png"));
  EXPECT_FALSE(images->reload("images/none.png"));
  EXPECT_FALSE(fonts->reload("fonts/text.ttf"));
  EXPECT_THAT(liveImages, IsEmpty());
  EXPECT_THAT(liveFonts, IsEmpty());
}

TEST_F(AssetFilesTest, FilesWithTwiceThePixelsFollowToo) {
  put("images/density.png", "images/a.png");
  put("images/density@2x.png", "images/a@2x.png");
  const ImageHandle a = images->load("images/a.png");
  const glm::uvec2 size = a.size();
  const ImageId one = a.id(1.0F);
  put("images/icon-128.png", "images/a@2x.png");
  EXPECT_FALSE(images->reload("images/a@2x.png")) << "no window needed it yet";
  const ImageId two = a.id(2.0F);
  EXPECT_EQ(liveImages.at(two), glm::uvec2(128, 128));
  put("images/density@2x.png", "images/a@2x.png");
  EXPECT_TRUE(images->reload("images/a@2x.png"));
  EXPECT_NE(a.id(2.0F), two);
  EXPECT_EQ(a.id(1.0F), one) << "the other one stays";
  EXPECT_EQ(a.size(), size) << "that of the ordinary file";
}

TEST_F(AssetFilesTest, AFileWithTwiceThePixelsCanComeLaterOrBeAlone) {
  const ImageHandle a = images->load("images/a.png");
  put("images/icon-128.png", "images/a@2x.png");
  EXPECT_TRUE(images->reload("images/a@2x.png"));
  EXPECT_EQ(liveImages.at(a.id(2.0F)), glm::uvec2(128, 128));
  EXPECT_EQ(liveImages.at(a.id(1.0F)), glm::uvec2(4, 2));
  EXPECT_EQ(a.size(), glm::uvec2(4, 2));

  put("images/icon-128.png", "images/b@2x.png");
  const ImageHandle b = images->load("images/b.png");
  EXPECT_EQ(b.size(), glm::uvec2(64, 64));
  put("images/pixels-4x2.png", "images/b@2x.png");
  EXPECT_TRUE(images->reload("images/b@2x.png"));
  EXPECT_EQ(b.size(), glm::uvec2(2, 1));
}

TEST_F(AssetFilesTest, AFontReadAgainIsTheSameObjectWithOtherGlyphs) {
  const FontHandle text = fonts->load("fonts/text.ttf");
  const std::shared_ptr<SlugFont>& object = text.font();
  const SlugFont* const same = object.get();
  const FontId before = text.id();
  const std::uint64_t version = object->version();
  const float ascender = object->metrics().ascender;
  const std::shared_ptr<const ShapedRun> run = object->shape("Hello \xC3\xA4");
  const float width = run->width;
  put("fonts/NotoSansHebrew-Regular.ttf", "fonts/text.ttf");
  EXPECT_TRUE(fonts->reload("fonts/text.ttf"));
  EXPECT_EQ(text.font().get(), same);
  EXPECT_NE(text.id(), before);
  EXPECT_NE(object->version(), version);
  EXPECT_NE(object->metrics().ascender, ascender);
  EXPECT_NE(object->shape("Hello \xC3\xA4")->width, width) << "nothing shaped before is used";
  EXPECT_EQ(run->width, width) << "but it can still be held";
  EXPECT_THAT(liveFonts, ElementsAre(::testing::Pair(text.id(), object)));
  // Glyphs that were built are built again.
  put("fonts/Inter-Regular.ttf", "fonts/text.ttf");
  EXPECT_TRUE(fonts->reload("fonts/text.ttf"));
  object->ensureGlyphs(U"\u00E4");
  put("fonts/Inter-Regular.otf", "fonts/text.ttf");
  EXPECT_TRUE(fonts->reload("fonts/text.ttf"));
  EXPECT_TRUE(object->data().glyphIndices.contains(U'\u00E4'));
}

TEST_F(AssetFilesTest, FontsWithAFallbackShapeAnewWhenItChanges) {
  put("fonts/NotoSansHebrew-Regular.ttf", "fonts/more.ttf");
  const FontHandle text = fonts->load("fonts/text.ttf");
  const FontHandle more = fonts->load("fonts/more.ttf");
  text.setFallbacks({more});
  const std::string shalom = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";
  EXPECT_EQ(text.font()->shape(shalom)->glyphs.front().font, 1);
  const FontId before = text.id();
  put("fonts/Inter-Regular.ttf", "fonts/more.ttf");  // no Hebrew
  EXPECT_TRUE(fonts->reload("fonts/more.ttf"));
  EXPECT_NE(text.id(), before) << "layouts with it are measured again";
  EXPECT_THAT(text.font()->fallbacks(), ElementsAre(more.font()));
  const std::shared_ptr<const ShapedRun> run = text.font()->shape(shalom);
  EXPECT_EQ(run->glyphs.front().font, 0) << "none has it: the first font's box";
  // And its own file: the fallbacks stay.
  put("fonts/NotoSansArabic-Regular.ttf", "fonts/text.ttf");
  EXPECT_TRUE(fonts->reload("fonts/text.ttf"));
  EXPECT_THAT(text.font()->fallbacks(), ElementsAre(more.font()));
  EXPECT_EQ(liveFonts.size(), 2U);
}

TEST_F(AssetFilesTest, APartOfATextHasItsOwnFontFile) {
  put("fonts/NotoSansCJK-Regular.otf", "fonts/part.ttf");
  const FontHandle text = fonts->load("fonts/text.ttf");
  const flecs::world world;
  registerSceneComponents(world);
  registerFontAssets(world, *fonts, "fonts/text.ttf");
  const flecs::entity label = world.entity().set<TextVisual>(
      {.text = "one two", .spans = {{.begin = 0, .end = 3, .fontPath = "fonts/part.ttf"}, {.begin = 4, .end = 7, .underline = true}}});
  const TextVisual& visual = label.get<TextVisual>();
  EXPECT_EQ(visual.font, text);
  EXPECT_EQ(visual.spans[0].font, fonts->load("fonts/part.ttf"));
  EXPECT_FALSE(visual.spans[1].font) << "a part without a font has the text's, not the default";
}

TEST_F(AssetFilesTest, WordListsCountForAllFontsAndLayOutTextsAgain) {
  const fs::path thai = fs::absolute(plum::testing_support::testWords()) / "thai/thai.words";  // with a drive in Wine
  const std::string text = "\xE0\xB8\x97\xE0\xB8\xB8\xE0\xB8\x81\xE0\xB8\x84\xE0\xB8\x99";  // "every person", two words
  const FontHandle first = fonts->load("fonts/text.ttf");
  const FontId before = first.id();
  EXPECT_EQ(first.font()->shape(text)->pieces.size(), 1U);
  EXPECT_FALSE(fonts->loadWords("no.words"));
  EXPECT_FALSE(fonts->loadWords("fonts/text.ttf")) << "no word list";
  std::string said;
  setMessageHandler([&said](const Message& message) { said += message.text; });
  EXPECT_FALSE(fonts->loadWords("fonts")) << "a folder opens on some systems, but cannot be read";
  setMessageHandler({});
  EXPECT_THAT(said, HasSubstr("cannot read the file"));
  EXPECT_EQ(first.id(), before);

  EXPECT_TRUE(fonts->loadWords(thai));
  const FontId with = first.id();
  EXPECT_NE(with, before) << "layouts with it are measured again";
  EXPECT_EQ(first.font()->shape(text)->pieces.size(), 2U);
  EXPECT_TRUE(fonts->loadWords(thai)) << "a second time changes nothing";
  EXPECT_EQ(first.id(), with);
  put("fonts/Inter-Regular.ttf", "fonts/later.ttf");
  EXPECT_EQ(fonts->load("fonts/later.ttf").font()->shape(text)->pieces.size(), 2U);

  fonts->unloadWords();
  EXPECT_NE(first.id(), with);
  EXPECT_EQ(first.font()->shape(text)->pieces.size(), 1U);
  EXPECT_EQ(liveFonts.size(), 1U);
}

TEST_F(AssetFilesTest, AFontThatCannotBeReadAgainStays) {
  const FontHandle text = fonts->load("fonts/text.ttf");
  const FontId before = text.id();
  const float width = text.font()->shape("Hello")->width;
  write("fonts/text.ttf", "no font");
  EXPECT_ANY_THROW((void)fonts->reload("fonts/text.ttf"));
  EXPECT_EQ(text.id(), before);
  EXPECT_EQ(text.font()->shape("Hello")->width, width);
}

// --- Followed while the program runs --------------------------------------------------------------

#if PLUM_DEV_TOOLS

struct AssetWatchTest : AssetFilesTest {
  AssetWatchTest() {
    world = std::make_unique<flecs::world>();
    ui = std::make_unique<UiSystem>(*world);
    root = world->entity("scene").set<Transform2D>({}).set<LayoutContainer>({});
    registerImageAssets(*world, *images);
    registerFontAssets(*world, *fonts, "fonts/text.ttf");
  }
  ~AssetWatchTest() override {
    ui.reset();
    world.reset();  // before the caches
  }
  AssetWatchTest(const AssetWatchTest&) = delete;
  AssetWatchTest& operator=(const AssetWatchTest&) = delete;

  void watch() {
    dev::watchAssets(*world, {.interval = std::chrono::milliseconds{5}, .reloaded = [this](const dev::AssetReload& r) {
                                reports.push_back(r.file + (r.error.empty() ? "" : ": " + r.error));
                              }});
  }
  void frame() {
    ui->update(root, {.seconds = seconds += 0.016F}, renderer);
    ui->draw(root, renderer);
  }
  std::vector<std::string> next(std::size_t count = 1) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    while (reports.size() < count && std::chrono::steady_clock::now() < end) {
      frame();
      std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    return std::exchange(reports, {});
  }
  std::vector<std::string> settle() {
    for (int i = 0; i < 20; ++i) {
      frame();
      std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    return std::exchange(reports, {});
  }

  std::unique_ptr<flecs::world> world;
  std::unique_ptr<UiSystem> ui;
  flecs::entity root;
  float seconds{0.0F};
  std::vector<std::string> reports;
};

TEST_F(AssetWatchTest, AChangedImageIsLaidOutAndDrawnAnew) {
  const flecs::entity own = spawn(root, ImageVisual{.path = "images/a.png"}, LayoutItem{});
  const flecs::entity chosen = spawn(root, ImageVisual{.path = "images/a.png", .size = {30, 30}}, LayoutItem{});
  const flecs::entity below = spawn(root, BoxVisual{.size = {5, 5}}, LayoutItem{SizeRule::fixed(5), SizeRule::fixed(5)});
  watch();
  frame();
  const float before = below.get<Transform2D>().position.y;
  const ImageId old = own.get<ImageVisual>().image.id();
  std::vector<ImageId> drawn;
  ON_CALL(renderer, drawImage(_)).WillByDefault([&](const Image& image) { drawn.push_back(image.image); });
  put("images/icon-128.png", "images/a.png");
  EXPECT_THAT(next(), ElementsAre("images/a.png"));
  drawn.clear();
  frame();
  EXPECT_EQ(own.get<ImageVisual>().size, glm::vec2(128, 128)) << "it had the file's size";
  EXPECT_EQ(chosen.get<ImageVisual>().size, glm::vec2(30, 30));
  EXPECT_EQ(below.get<Transform2D>().position.y, before + 126.0F);
  EXPECT_THAT(drawn, ElementsAre(_, _));
  EXPECT_THAT(drawn, Not(Contains(old)));
  EXPECT_THAT(settle(), IsEmpty()) << "once";
}

TEST_F(AssetWatchTest, ATextIsLaidOutAnewWhenTheFontOfAPartChanges) {
  put("fonts/NotoSansArabic-Regular.ttf", "fonts/part.ttf");  // has digits, of other widths
  const flecs::entity text = spawn(root, TextVisual{.text = "1234 is a number", .size = 20}, LayoutItem{});
  frame();
  const float plain = text.get<LayoutRect>().size.x;
  text.ensure<TextVisual>().spans = {{.begin = 0, .end = 4, .fontPath = "fonts/part.ttf"}};
  text.modified<TextVisual>();
  frame();
  const float styled = text.get<LayoutRect>().size.x;
  EXPECT_NE(styled, plain);
  text.ensure<TextVisual>().spans[0].color = glm::vec4{1, 0, 0, 1};
  text.modified<TextVisual>();
  frame();
  EXPECT_EQ(text.get<LayoutRect>().size.x, styled);
  watch();
  put("fonts/Inter-Regular.ttf", "fonts/part.ttf");
  EXPECT_THAT(next(), ElementsAre("fonts/part.ttf"));
  frame();
  EXPECT_FLOAT_EQ(text.get<LayoutRect>().size.x, plain) << "the part's file is the text's font now";
}

TEST_F(AssetWatchTest, AChangedFontIsLaidOutAnew) {
  const flecs::entity text = spawn(root, TextVisual{.text = "Hello world", .size = 20}, LayoutItem{});
  const flecs::entity field = spawn(root, TextField{.textSize = 20}, LayoutItem{.width = SizeRule::fixed(100)});
  watch();
  frame();
  frame();
  const glm::vec2 before = text.get<LayoutRect>().size;
  const float fieldHeight = field.get<LayoutRect>().size.y;
  const std::uint64_t mismatches = layoutMismatchesInProcess();
  put("fonts/NotoSansCJK-Regular.otf", "fonts/text.ttf");
  EXPECT_THAT(next(), ElementsAre("fonts/text.ttf"));
  frame();
  EXPECT_NE(text.get<LayoutRect>().size.x, before.x);
  EXPECT_NE(text.get<LayoutRect>().size.y, before.y) << "the line metrics";
  EXPECT_NE(field.get<LayoutRect>().size.y, fieldHeight);
  EXPECT_EQ(field.get<TextFieldState>().fontData, text.get<TextVisual>().font.font());
  EXPECT_EQ(layoutMismatchesInProcess(), mismatches) << "nothing kept from before";
}

TEST_F(AssetWatchTest, ABrokenOrDeletedFileKeepsTheOldOneAndIsSaidOnce) {
  const flecs::entity image = spawn(root, ImageVisual{.path = "images/a.png"});
  watch();
  frame();
  const ImageId before = image.get<ImageVisual>().image.id();
  write("images/a.png", "half");
  const std::vector<std::string> broken = next();
  EXPECT_THAT(broken, ElementsAre(HasSubstr("images/a.png: ")));
  EXPECT_THAT(settle(), IsEmpty());
  fs::remove(folder / "images/a.png");
  EXPECT_THAT(next(), ElementsAre(HasSubstr("images/a.png: ")));
  EXPECT_THAT(settle(), IsEmpty());
  EXPECT_EQ(image.get<ImageVisual>().image.id(), before);
  EXPECT_FALSE(image.get<ImageVisual>().image.isMissing());
  // There again.
  put("images/icon-128.png", "images/a.png");
  EXPECT_THAT(next(), ElementsAre("images/a.png"));
  EXPECT_EQ(image.get<ImageVisual>().size, glm::vec2(128, 128));
}

TEST_F(AssetWatchTest, FilesNothingShowsAreNoNews) {
  put("images/icon-128.png", "images/other.png");
  spawn(root, ImageVisual{.path = "images/a.png"});
  watch();
  put("images/density.png", "images/other.png");
  put("images/density.png", "images/new.png");
  fs::remove(folder / "images/other.png");
  write("fonts/broken.otf", "no font");
  EXPECT_THAT(settle(), IsEmpty());
  // In one go, and a new configuration does not start over.
  watch();
  EXPECT_THAT(settle(), IsEmpty());
  put("images/icon-128.png", "images/a.png");
  put("fonts/Inter-Regular.otf", "fonts/text.ttf");
  EXPECT_THAT(next(2), UnorderedElementsAre("images/a.png", "fonts/text.ttf"));
}

TEST_F(AssetWatchTest, WithoutCachesOrAFolderNothingIsWatched) {
  flecs::world other;
  dev::watchAssets(other);
  fs::remove_all(folder);
  watch();
  EXPECT_THAT(settle(), IsEmpty());
}

#endif

}  // namespace
