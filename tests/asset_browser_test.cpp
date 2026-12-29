// SPDX-License-Identifier: MPL-2.0
// The Inspector's Assets panel (plum/dev/src/asset_browser.cpp): the application's asset
// folder as a tree that reads folders as they are expanded, and previews of images (fitted,
// over a checkered backdrop) and fonts (sample lines in a script the font has).
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "plum/dev/dev_mode.hpp"

#if PLUM_DEV_TOOLS

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <fruit/fruit.h>

#include "asset_browser.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/render/affine2d.hpp"
#include "ids.hpp"
#include "fake_windows.hpp"
#include "mocks.hpp"
#include "test_paths.hpp"

namespace {

using namespace plum;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::NiceMock;
using ::testing::Return;
namespace fs = std::filesystem;

fruit::Component<IImageCache, IFontCache> getCaches(IRenderer* renderer, AssetConfig* config) {
  return fruit::createComponent()
      .bindInstance(*renderer)
      .bindInstance(*config)
      .install(getImageCacheComponent)
      .install(getFontCacheComponent);
}

class AssetBrowserTest : public ::testing::Test {
 protected:
  void SetUp() override {
    // One folder per test: they run in parallel.
    folder = fs::path{::testing::TempDir()} /
             (std::string{"plum-assets-"} + ::testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(folder);
    fs::create_directories(folder / "images" / "more");
    fs::create_directories(folder / "fonts");
    const fs::path assets{plum::testing_support::testAssets()};
    fs::copy_file(assets / "images" / "icon-128.png", folder / "images" / "icon.png");
    fs::copy_file(assets / "images" / "pixels-4x2.png", folder / "images" / "Pixels.PNG");
    fs::copy_file(assets / "fonts" / "Inter-Regular.ttf", folder / "fonts" / "inter.ttf");
    fs::copy_file(assets / "fonts" / "NotoSansHebrew-Regular.ttf", folder / "fonts" / "hebrew.ttf");
    write("images/broken.png", "no image");
    write("fonts/broken.otf", "no font");
    write("readme.txt", "hello");
    write(".hidden", "");

    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
    ON_CALL(renderer, contentScale()).WillByDefault(Return(1.0F));
    ON_CALL(renderer, addSurface(_)).WillByDefault([this](IWindow&) { return testing_support::next(lastSurface); });
    ON_CALL(renderer, currentSurface()).WillByDefault([this] { return current; });
    ON_CALL(renderer, beginSurface(_, _, _)).WillByDefault([this](SurfaceId id, FramebufferSize, float) { current = id; });
    ON_CALL(renderer, addImage(_)).WillByDefault([this](const ImageData&) { return testing_support::next(lastImage); });
    ON_CALL(renderer, addFont(_)).WillByDefault([this](const std::shared_ptr<SlugFont>&) { return testing_support::next(lastFont); });
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const Box& box) { boxes.push_back({current, box}); });
    ON_CALL(renderer, drawImage(_)).WillByDefault([this](const Image& image) { images.push_back({current, image}); });

    config = {.root = folder, .imagesInBackground = false};
    injector = std::make_unique<fruit::Injector<IImageCache, IFontCache>>(getCaches, static_cast<IRenderer*>(&renderer), &config);
    world = std::make_unique<flecs::world>();
    ui = std::make_unique<UiSystem>(*world);
    ui->setWindowSystem(&system, &mainWindow);
    root = world->entity().set<Transform2D>({});
  }
  void TearDown() override {
    ui.reset();  // the Inspector's world and the application's hold handles of the caches
    world.reset();
    injector.reset();
    fs::remove_all(folder);
  }

  void write(const std::string& path, std::string_view text) const { std::ofstream{folder / path} << text; }
  void registerCaches() {
    registerImageAssets(*world, *injector->get<IImageCache*>());
    registerFontAssets(*world, *injector->get<IFontCache*>());
  }
  void frame(float passed = 0.016F) {
    seconds += passed;
    ui->update(root, {.seconds = seconds}, renderer);
    boxes.clear();
    images.clear();
    ui->draw(root, renderer);
  }
  // Dev mode with the Assets tab in front.
  void open() {
    dev::setEnabled(*ui, true);
    frame();
    const flecs::entity tabs = assetTabs();
    Tabs& bar = tabs.ensure<Tabs>();
    bar.selected = static_cast<int>(std::ranges::find(bar.labels, std::string{"Assets"}) - bar.labels.begin());
    tabs.modified<Tabs>();
    frame();
    frame();
  }
  [[nodiscard]] flecs::entity assetTabs() const {
    flecs::entity found;
    dev::inspectorWindow(*ui).world().each([&](flecs::entity e, const Tabs& tabs) {
      if (std::ranges::contains(tabs.labels, std::string{"Assets"})) {
        found = e;
      }
    });
    return found;
  }
  void select(std::string_view path) {
    dev::selectAsset(*ui, path);
    frame();
    frame();
    frame();
  }
  // The tree's rows, indented by two spaces per level.
  [[nodiscard]] std::vector<std::string> rows() const {
    std::vector<std::string> found;
    for (const TreeItem& item : dev::assetTree(*ui).get<TreeView>().items) {
      found.push_back(std::string(static_cast<std::size_t>(item.depth) * 2, ' ') + item.label);
    }
    return found;
  }
  // The visible texts of the preview.
  [[nodiscard]] std::vector<const TextVisual*> texts() const {
    std::vector<const TextVisual*> found;
    collect(dev::assetPreview(*ui), found);
    return found;
  }
  static void collect(flecs::entity e, std::vector<const TextVisual*>& found) {
    if (e.has<Hidden>()) {
      return;
    }
    if (const TextVisual* text = e.try_get<TextVisual>()) {
      found.push_back(text);
    }
    e.children([&](flecs::entity child) { collect(child, found); });
  }
  [[nodiscard]] bool says(std::string_view text) const {
    return std::ranges::any_of(texts(), [text](const TextVisual* t) { return t->text.contains(text); });
  }

  struct DrawnBox {
    SurfaceId surface;
    Box box;
  };
  struct DrawnImage {
    SurfaceId surface;
    Image image;
  };
  fs::path folder;
  NiceMock<testing_support::MockRenderer> renderer;
  NiceMock<testing_support::MockWindow> mainWindow;
  testing_support::FakeWindowSystem system;
  AssetConfig config;
  SurfaceId lastSurface{0};
  SurfaceId current{kMainSurface};
  ImageId lastImage{0};
  FontId lastFont{0};
  float seconds{0.0F};
  std::vector<DrawnBox> boxes;
  std::vector<DrawnImage> images;
  std::unique_ptr<fruit::Injector<IImageCache, IFontCache>> injector;
  std::unique_ptr<flecs::world> world;
  std::unique_ptr<UiSystem> ui;
  flecs::entity root;
};

TEST(AssetKindTest, FollowsTheExtensionInAnyCase) {
  EXPECT_EQ(dev::assetKind("a/b.png"), dev::AssetKind::Image);
  EXPECT_EQ(dev::assetKind("B.JPEG"), dev::AssetKind::Image);
  EXPECT_EQ(dev::assetKind("x.Otf"), dev::AssetKind::Font);
  EXPECT_EQ(dev::assetKind("a/Song.OGG"), dev::AssetKind::Sound);
  EXPECT_EQ(dev::assetKind("a.wav"), dev::AssetKind::Sound);
  EXPECT_EQ(dev::assetKind("png"), dev::AssetKind::Other);
  EXPECT_EQ(dev::assetKind("shader.sc"), dev::AssetKind::Other);
}

TEST_F(AssetBrowserTest, FoldersAreReadWhenExpandedAndFollowTheDisk) {
  registerCaches();
  open();
  EXPECT_THAT(rows(), ElementsAre("fonts", "images", "readme.txt"));  // folders first, no hidden files
  const flecs::entity tree = dev::assetTree(*ui);
  setTreeExpanded(tree, tree.get<TreeView>().items[1].key, true);
  tree.emit<TreeToggled>({.key = tree.get<TreeView>().items[1].key, .expanded = true});
  frame();
  EXPECT_THAT(rows(), ElementsAre("fonts", "images", "  more", "  broken.png", "  icon.png", "  Pixels.PNG", "readme.txt"));

  // New and deleted files show at the next look, at most once a second.
  write("images/new.png", "");
  fs::remove(folder / "readme.txt");
  frame();
  EXPECT_FALSE(std::ranges::contains(rows(), std::string{"  new.png"}));
  frame(1.1F);
  EXPECT_THAT(rows(), ElementsAre("fonts", "images", "  more", "  broken.png", "  icon.png", "  new.png", "  Pixels.PNG"));

  // Behind another tab the panel does not look at the disk.
  const flecs::entity tabs = assetTabs();
  tabs.ensure<Tabs>().selected = 0;
  tabs.modified<Tabs>();
  frame();
  fs::remove(folder / "images" / "new.png");
  frame(1.1F);
  EXPECT_TRUE(std::ranges::contains(rows(), std::string{"  new.png"}));
}

TEST_F(AssetBrowserTest, ACollapsedFolderHidesWhatIsInItAndOpensAsItWas) {
  registerCaches();
  open();
  const flecs::entity tree = dev::assetTree(*ui);
  const auto toggle = [&](std::string_view label, bool expanded) {
    const std::vector<TreeItem> items = tree.get<TreeView>().items;
    const auto item = std::ranges::find(items, label, &TreeItem::label);
    ASSERT_NE(item, items.end());
    setTreeExpanded(tree, item->key, expanded);
    tree.emit<TreeToggled>({.key = item->key, .expanded = expanded});
    frame();
    frame();
  };
  write("images/more/deep.png", "");
  toggle("images", true);
  toggle("more", true);
  const std::vector<std::string> all = rows();
  ASSERT_TRUE(std::ranges::contains(all, std::string{"    deep.png"}));
  toggle("images", false);
  EXPECT_THAT(rows(), ElementsAre("fonts", "images", "readme.txt"));
  frame(1.1F);
  EXPECT_THAT(rows(), ElementsAre("fonts", "images", "readme.txt")) << "also after a look at the disk";
  toggle("images", true);
  EXPECT_EQ(rows(), all);
  // Deleted while it is collapsed.
  toggle("images", false);
  fs::remove_all(folder / "images");
  frame(1.1F);
  EXPECT_THAT(rows(), ElementsAre("fonts", "readme.txt"));
}

TEST_F(AssetBrowserTest, EveryRowHasTheIconOfItsKind) {
  registerCaches();
  write("click.wav", "");
  open();
  setTreeExpanded(dev::assetTree(*ui), dev::assetTree(*ui).get<TreeView>().items[0].key, true);
  select("fonts/inter.ttf");
  const TreeView view = dev::assetTree(*ui).get<TreeView>();
  const std::vector<TreeIcon> icons = dev::assetIcons();
  EXPECT_EQ(view.icons, icons);
  const auto iconOf = [&](std::string_view label) {
    return std::ranges::find(view.items, std::string{label}, &TreeItem::label)->icon;
  };
  EXPECT_EQ(iconOf("inter.ttf"), static_cast<int>(dev::AssetKind::Font));
  EXPECT_EQ(iconOf("click.wav"), static_cast<int>(dev::AssetKind::Sound));
  EXPECT_EQ(iconOf("readme.txt"), static_cast<int>(dev::AssetKind::Other));
  EXPECT_EQ(iconOf("images"), static_cast<int>(icons.size()) - 1);
  select("images/icon.png");
  EXPECT_EQ(std::ranges::find(dev::assetTree(*ui).get<TreeView>().items, std::string{"icon.png"}, &TreeItem::label)->icon,
            static_cast<int>(dev::AssetKind::Image));
  select("click.wav");
  EXPECT_TRUE(says("sound file"));
}

// Files dragged out of the tree, by the pointer in the Inspector's window.
class AssetDragTest : public AssetBrowserTest {
 protected:
  void SetUp() override {
    AssetBrowserTest::SetUp();
    registerCaches();
  }
  void openWith(flecs::entity selected) {
    open();
    dev::selectAsset(*ui, "images/icon.png");  // opens the folder
    dev::select(*ui, selected);
    showAssets();
  }
  void showAssets() {
    frame();
    const flecs::entity tabs = assetTabs();
    const Tabs& bar = tabs.get<Tabs>();
    tabs.ensure<Tabs>().selected = static_cast<int>(std::ranges::find(bar.labels, std::string{"Assets"}) - bar.labels.begin());
    tabs.modified<Tabs>();
    frame();
    frame();
    frame();
  }
  void pointer(glm::vec2 at, bool down) {
    system.made.front()->pointerState = {.position = at, .primaryDown = down, .inside = true};
    frame();
  }
  static glm::vec2 centerOf(flecs::entity e) {
    return transformPoint(e.get<WorldTransform2D>().matrix, e.get<LayoutRect>().size * 0.5F);
  }
  // Holds the file `label` over `to`.
  void drag(std::string_view label, glm::vec2 to) {
    const flecs::entity tree = dev::assetTree(*ui);
    const auto item = std::ranges::find(tree.get<TreeView>().items, std::string{label}, &TreeItem::label);
    ASSERT_NE(item, tree.get<TreeView>().items.end()) << label;
    const flecs::entity row = treeRow(tree, item->key);
    ASSERT_TRUE(row.is_valid()) << label;
    const glm::vec2 from = centerOf(row);
    pointer(from, false);
    pointer(from, true);
    pointer(glm::mix(from, to, 0.5F), true);
    pointer(to, true);
    pointer(to, true);
  }
  void drop(std::string_view label, glm::vec2 to) {
    drag(label, to);
    pointer(to, false);
    frame();
  }
  [[nodiscard]] glm::vec2 onDetails() const {
    const flecs::entity x = dev::detailEditor(*ui, world->component<Transform2D>(), "position.x");
    return centerOf(x);
  }
  [[nodiscard]] glm::vec2 inView(glm::vec2 at) const {
    return transformPoint(dev::renderViewTransform(*ui).value_or(glm::mat3{1.0F}), at);
  }
  [[nodiscard]] bool inspectorSays(std::string_view text) const {
    bool found = false;
    dev::inspectorWindow(*ui).world().each([&](const TextVisual& visual) { found = found || visual.text.contains(text); });
    return found;
  }
  static std::vector<flecs::entity> imagesIn(flecs::entity parent) {
    std::vector<flecs::entity> found;
    parent.children([&](flecs::entity c) {
      if (c.has<ImageVisual>()) {
        found.push_back(c);
      }
    });
    return found;
  }
};

TEST_F(AssetDragTest, APinnedPanelTakesAFileForItsOwnEntity) {
  const flecs::entity box = spawn(root, Transform2D{.position = {50, 50}}, BoxVisual{.size = {60, 60}});
  const flecs::entity other = spawn(root, Transform2D{.position = {250, 50}}, BoxVisual{.size = {60, 60}});
  openWith(other);
  system.made.front()->setSize({1500, 800});  // room for the pinned panels beside the others
  frame();
  frame();
  dev::pin(*ui, box, dev::PinKind::Details);
  dev::pin(*ui, box, dev::PinKind::Render);
  frame();
  frame();
  frame();
  const flecs::entity x = dev::detailEditor(*ui, world->component<Transform2D>(), "position.x", box);
  ASSERT_TRUE(x.is_valid());
  drop("icon.png", centerOf(x));
  EXPECT_TRUE(box.has<ImageVisual>());
  EXPECT_FALSE(other.has<ImageVisual>());
  const std::optional<glm::mat3> view = dev::renderViewTransform(*ui, box);
  ASSERT_TRUE(view.has_value());
  drop("icon.png", transformPoint(*view, {50, 50}));
  EXPECT_THAT(imagesIn(box), ::testing::SizeIs(1));
  EXPECT_TRUE(imagesIn(other).empty());
}

TEST_F(AssetDragTest, AnImageDroppedOnTheDetailsIsTheSelectedEntitys) {
  const flecs::entity box = spawn(root, Transform2D{.position = {50, 50}}, BoxVisual{.size = {60, 60}});
  openWith(box);
  std::optional<float> labelZ;
  std::vector<Box> drawn;
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const Text& text) {
    if (text.utf8.contains("Image of Box")) {
      labelZ = text.z;
    }
  });
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const Box& b) { drawn.push_back(b); });
  drag("icon.png", onDetails());
  EXPECT_TRUE(inspectorSays("Image of Box"));
  // The label is drawn in front of everything, its text in front of its box.
  ASSERT_TRUE(labelZ.has_value());
  for (const Box& b : drawn) {
    EXPECT_GT(*labelZ, b.z);
  }
  EXPECT_FALSE(box.has<ImageVisual>()) << "only at the release";
  pointer(onDetails(), false);
  frame();
  ASSERT_TRUE(box.has<ImageVisual>());
  EXPECT_EQ(box.get<ImageVisual>().path, "images/icon.png");
  EXPECT_EQ(box.get<ImageVisual>().size, glm::vec2(128, 128));
  EXPECT_FALSE(inspectorSays("Image of Box"));
  EXPECT_EQ(dev::selected(*ui), box);

  // Another one in its place, with its own size; a size that was set stays.
  drop("Pixels.PNG", onDetails());
  EXPECT_EQ(box.get<ImageVisual>().path, "images/Pixels.PNG");
  EXPECT_EQ(box.get<ImageVisual>().size, glm::vec2(4, 2));
  box.ensure<ImageVisual>().size = {30, 30};
  box.modified<ImageVisual>();
  drop("icon.png", onDetails());
  EXPECT_EQ(box.get<ImageVisual>().size, glm::vec2(30, 30));
  dev::undoStack(*ui)->undo();
  dev::undoStack(*ui)->undo();
  EXPECT_EQ(box.get<ImageVisual>().path, "images/icon.png");
  EXPECT_EQ(box.get<ImageVisual>().size, glm::vec2(128, 128));
  dev::undoStack(*ui)->undo();
  EXPECT_FALSE(box.has<ImageVisual>());
}

TEST_F(AssetDragTest, EscapeCancelsTheDrag) {
  const flecs::entity box = spawn(root, Transform2D{.position = {50, 50}}, BoxVisual{.size = {60, 60}});
  openWith(box);
  drag("icon.png", onDetails());
  ASSERT_TRUE(inspectorSays("Image of Box"));
  system.made.front()->events = {KeyEvent{.key = Key::Escape, .action = KeyAction::Press}};
  pointer(onDetails(), true);
  system.made.front()->events.clear();
  EXPECT_FALSE(inspectorSays("Image of Box"));
  pointer(onDetails(), true);
  EXPECT_FALSE(inspectorSays("Image of Box"));
  pointer(onDetails(), false);
  frame();
  EXPECT_FALSE(box.has<ImageVisual>());
  EXPECT_EQ(dev::selected(*ui), box);
}

TEST_F(AssetDragTest, AnImageDroppedInTheRenderViewIsANewChildWhereItWasDropped) {
  // Turned and scaled: the place is found in the parent's own coordinates.
  const flecs::entity card = spawn(root, Transform2D{.position = {300, 200}, .rotation = 0.6F, .scale = {1.5F, 1.5F}},
                                   BoxVisual{.size = {200, 100}, .pivot = {0, 0}});
  openWith(card);
  const glm::vec2 local{150, 30};
  drop("icon.png", inView(transformPoint(card.get<WorldTransform2D>().matrix, local)));
  ASSERT_EQ(imagesIn(card).size(), 1U);
  const flecs::entity made = imagesIn(card)[0];
  EXPECT_NEAR(made.get<Transform2D>().position.x, local.x, 0.01F);
  EXPECT_NEAR(made.get<Transform2D>().position.y, local.y, 0.01F);
  EXPECT_EQ(dev::selected(*ui), made);
  EXPECT_TRUE(dev::assetTree(*ui).is_valid());
  EXPECT_EQ(assetTabs().get<Tabs>().labels[static_cast<std::size_t>(assetTabs().get<Tabs>().selected)], "Assets");
  dev::undoStack(*ui)->undo();
  frame();
  EXPECT_TRUE(imagesIn(card).empty());
}

TEST_F(AssetDragTest, InAContainerLayoutPlacesTheImage) {
  const flecs::entity column = spawn(root, Transform2D{.position = {100, 100}}, BoxVisual{},
                                     LayoutContainer{.direction = LayoutDirection::Column, .padding = glm::vec4{10}, .gap = 5},
                                     LayoutItem{SizeRule::fixed(200), SizeRule::fit()});
  const flecs::entity box = spawn(column, BoxVisual{}, LayoutItem{SizeRule::fixed(50), SizeRule::fixed(50)});
  openWith(column);
  // Over the box, which holds nothing itself: into the column around it.
  drop("Pixels.PNG", inView(centerOf(box)));
  ASSERT_EQ(imagesIn(column).size(), 1U);
  EXPECT_TRUE(imagesIn(box).empty());
  const flecs::entity made = imagesIn(column)[0];
  frame();
  ASSERT_TRUE(made.has<LayoutRect>());
  EXPECT_EQ(made.get<LayoutRect>().size, glm::vec2(4, 2));
  EXPECT_FLOAT_EQ(made.get<Transform2D>().position.y, 65);

  // The handles in the render view give it another size at once.
  frame();
  const std::optional<glm::vec2> corner = dev::renderViewHandlePosition(*ui, dev::Handle::BottomRight);
  ASSERT_TRUE(corner.has_value());
  // The image is small: its handles stand off it, and the distance dragged counts.
  const glm::mat3 image = made.get<WorldTransform2D>().matrix;
  const glm::vec2 to = *corner + inView(transformPoint(image, {60, 30})) - inView(transformPoint(image, {4, 2}));
  pointer(*corner, false);
  pointer(*corner, true);
  pointer(to, true);
  pointer(to, false);
  frame();
  EXPECT_EQ(made.get<ImageVisual>().size, glm::vec2(60, 30));
  EXPECT_EQ(made.get<LayoutRect>().size, glm::vec2(60, 30));
  dev::undoStack(*ui)->undo();
  EXPECT_EQ(made.get<ImageVisual>().size, glm::vec2(4, 2));
}

TEST_F(AssetDragTest, AFontGoesToATextAndOtherFilesNowhere) {
  const flecs::entity box = spawn(root, Transform2D{.position = {50, 50}}, BoxVisual{.size = {60, 60}});
  const flecs::entity text = spawn(root, Transform2D{.position = {50, 200}}, TextVisual{.text = "Hello"});
  openWith(box);
  dev::selectAsset(*ui, "fonts/inter.ttf");
  frame();
  frame();
  drop("inter.ttf", onDetails());
  EXPECT_EQ(dev::undoStack(*ui)->undoCount(), 0U) << "a box has no text";
  dev::select(*ui, text);
  showAssets();
  drop("inter.ttf", onDetails());
  EXPECT_EQ(text.get<TextVisual>().fontPath, "fonts/inter.ttf");
  dev::undoStack(*ui)->undo();
  EXPECT_EQ(text.get<TextVisual>().fontPath, "");
  drag("readme.txt", onDetails());
  EXPECT_TRUE(inspectorSays("only images and fonts"));
  pointer(onDetails(), false);
  drop("icon.png", {5, 5});  // on neither panel
  EXPECT_FALSE(text.has<ImageVisual>());
  EXPECT_EQ(dev::undoStack(*ui)->undoCount(), 0U);
}

TEST_F(AssetDragTest, ATemplateGetsTheImageAndSoDoItsInstances) {
  const flecs::entity card = makeTemplate(*world, "Card", BoxVisual{}, LayoutContainer{.padding = glm::vec4{20}},
                                          LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)});
  const flecs::entity one = instantiate(root, card);
  openWith(card);
  const ClipRect pane = transformedBounds(dev::renderView(*ui).get<WorldTransform2D>().matrix, glm::vec2{0.0F},
                                          dev::renderView(*ui).get<LayoutRect>().size);
  drop("icon.png", (pane.min + pane.max) * 0.5F);
  frame();
  EXPECT_EQ(imagesIn(card).size(), 1U);
  ASSERT_EQ(imagesIn(one).size(), 1U);
  EXPECT_EQ(imagesIn(one)[0].get<ImageVisual>().path, "images/icon.png");
  // Its size is not given in the template: the image's own.
  EXPECT_EQ(imagesIn(card)[0].get<ImageVisual>().size, glm::vec2(0, 0));
  const flecs::entity own = instantiate(root, card);
  frame();
  ASSERT_EQ(imagesIn(own).size(), 1U);
  imagesIn(own)[0].ensure<ImageVisual>().size = {30, 30};
  imagesIn(own)[0].modified<ImageVisual>();
  // Resized in the preview: the template's image, and so the instances'.
  frame();
  const std::optional<glm::vec2> corner = dev::renderViewHandlePosition(*ui, dev::Handle::BottomRight);
  const std::optional<glm::vec2> anchor = dev::renderViewHandlePosition(*ui, dev::Handle::TopLeft);
  ASSERT_TRUE(corner && anchor);
  const glm::vec2 middle = (*corner + *anchor) * 0.5F;
  pointer(*corner, false);
  pointer(*corner, true);
  pointer(middle, true);
  pointer(middle, false);
  frame();
  EXPECT_EQ(imagesIn(card)[0].get<ImageVisual>().size, glm::vec2(64, 64));
  EXPECT_EQ(imagesIn(one)[0].get<ImageVisual>().size, glm::vec2(64, 64));
  EXPECT_EQ(imagesIn(own)[0].get<ImageVisual>().size, glm::vec2(30, 30)) << "a size of its own";
  dev::undoStack(*ui)->undo();
  frame();
  EXPECT_EQ(imagesIn(one)[0].get<ImageVisual>().size, glm::vec2(128, 128));
  EXPECT_FALSE(isOverridden<ImageVisual>(imagesIn(one)[0], "size"));
  EXPECT_TRUE(isOverridden<ImageVisual>(imagesIn(own)[0], "size"));
  // Another image in the template: its pixel size, where the size is not the instance's own.
  drop("Pixels.PNG", onDetails());
  frame();
  EXPECT_EQ(imagesIn(one)[0].get<ImageVisual>().path, "images/Pixels.PNG");
  EXPECT_EQ(imagesIn(one)[0].get<ImageVisual>().size, glm::vec2(4, 2));
  EXPECT_EQ(imagesIn(own)[0].get<ImageVisual>().size, glm::vec2(30, 30));
  dev::undoStack(*ui)->undo();
  frame();
  EXPECT_EQ(imagesIn(one)[0].get<ImageVisual>().size, glm::vec2(128, 128));
  dev::undoStack(*ui)->undo();
  frame();
  frame();
  EXPECT_TRUE(imagesIn(one).empty());
}

TEST_F(AssetBrowserTest, AnImageIsFittedOverACheckeredBackdropInTheInspectorsWindow) {
  registerCaches();
  open();
  select("images/icon.png");
  EXPECT_EQ(dev::selectedAsset(*ui), "images/icon.png");
  EXPECT_TRUE(std::ranges::contains(rows(), std::string{"  icon.png"})) << "its folder is opened";
  EXPECT_TRUE(says("images/icon.png"));
  EXPECT_TRUE(says("128 x 128 pixels"));

  ASSERT_EQ(images.size(), 1U);
  const Image drawn = images[0].image;
  EXPECT_EQ(images[0].surface, SurfaceId{1});
  EXPECT_FLOAT_EQ(drawn.size.x, drawn.size.y);
  const ClipRect pane = transformedBounds(dev::assetPreview(*ui).get<WorldTransform2D>().matrix, glm::vec2{0.0F},
                                          dev::assetPreview(*ui).get<LayoutRect>().size);
  const ClipRect at = transformedBounds(drawn.transform, drawn.center - (drawn.size * 0.5F), drawn.center + (drawn.size * 0.5F));
  EXPECT_GT(at.min.x, pane.min.x);
  EXPECT_GT(at.min.y, pane.min.y);
  EXPECT_LT(at.max.x, pane.max.x);
  EXPECT_LT(at.max.y, pane.max.y);
  // The squares fill the image's place, below it in the draw order.
  const auto squares = std::ranges::count_if(boxes, [&](const DrawnBox& b) {
    return b.surface == SurfaceId{1} && b.box.stack == drawn.stack && b.box.z < drawn.z && b.box.z > 0.0F &&
           b.box.center.x - (b.box.size.x * 0.5F) >= at.min.x - 0.01F && b.box.center.x + (b.box.size.x * 0.5F) <= at.max.x + 0.01F &&
           b.box.center.y - (b.box.size.y * 0.5F) >= at.min.y - 0.01F && b.box.center.y + (b.box.size.y * 0.5F) <= at.max.y + 0.01F;
  });
  EXPECT_GT(squares, 10);

  // Another file lets go of it; the preview's share was the only one.
  EXPECT_CALL(renderer, removeImage(_)).Times(::testing::AnyNumber());  // the placeholder too
  EXPECT_CALL(renderer, removeImage(drawn.image));
  select("images/broken.png");
  EXPECT_TRUE(images.empty()) << "no placeholder";
  EXPECT_TRUE(says("cannot be read as an image"));
  select("readme.txt");
  EXPECT_TRUE(says("5 bytes"));
}

// The file is fine: the application has no cache to load it with.
TEST_F(AssetBrowserTest, SaysWhenTheApplicationLoadsNoImages) {
  registerFontAssets(*world, *injector->get<IFontCache*>());
  open();
  select("images/icon.png");
  EXPECT_TRUE(says("this program does not load images"));
  EXPECT_FALSE(says("cannot be read as an image"));
  EXPECT_TRUE(images.empty());
}

TEST_F(AssetBrowserTest, AChangedImageIsLoadedAgainAndADeletedOneGoes) {
  registerCaches();
  open();
  select("images/icon.png");
  EXPECT_TRUE(says("128 x 128 pixels"));
  fs::copy_file(folder / "images" / "Pixels.PNG", folder / "images" / "icon.png", fs::copy_options::overwrite_existing);
  frame(1.1F);
  frame();
  EXPECT_TRUE(says("4 x 2 pixels"));
  ASSERT_EQ(images.size(), 1U);
  EXPECT_FLOAT_EQ(images[0].image.size.x, 4 * dev::AssetBrowser::kMaxZoom);
  fs::remove(folder / "images" / "icon.png");
  frame(1.1F);
  EXPECT_EQ(dev::selectedAsset(*ui), "");
  frame();
  EXPECT_TRUE(images.empty());
}

// The application holds the file too, so the preview shares what the caches have; they read
// it again (dev::watchAssets()).
TEST_F(AssetBrowserTest, ThePreviewFollowsWhatTheCachesReadAgain) {
  registerCaches();
  const ImageHandle held = injector->get<IImageCache*>()->load("images/icon.png");
  const FontHandle text = injector->get<IFontCache*>()->load("fonts/inter.ttf");
  open();
  select("images/icon.png");
  ASSERT_EQ(images.size(), 1U);
  const ImageId before = images[0].image.image;
  constexpr auto kOver = fs::copy_options::overwrite_existing;
  fs::copy_file(folder / "images" / "Pixels.PNG", folder / "images" / "icon.png", kOver);
  EXPECT_TRUE(injector->get<IImageCache*>()->reload("images/icon.png"));
  frame(1.1F);
  frame();
  ASSERT_EQ(images.size(), 1U);
  EXPECT_NE(images[0].image.image, before);
  EXPECT_EQ(images[0].image.image, held.id());
  EXPECT_FLOAT_EQ(images[0].image.size.x, 4 * dev::AssetBrowser::kMaxZoom);
  EXPECT_TRUE(says("4 x 2 pixels"));

  select("fonts/inter.ttf");
  EXPECT_TRUE(says("quick brown fox"));
  fs::copy_file(folder / "fonts" / "hebrew.ttf", folder / "fonts" / "inter.ttf", kOver);
  EXPECT_TRUE(injector->get<IFontCache*>()->reload("fonts/inter.ttf"));
  frame();
  frame();
  EXPECT_TRUE(text);
  EXPECT_FALSE(says("quick brown fox")) << "a sample in a script it has";
}

TEST_F(AssetBrowserTest, AnImageAndItsFileWithTwiceThePixelsAreOneRow) {
  const fs::path assets = plum::testing_support::testAssets() / "images";
  fs::copy_file(assets / "density.png", folder / "images" / "tile.png");
  fs::copy_file(assets / "density@2x.png", folder / "images" / "tile@2x.png");
  fs::copy_file(assets / "density@2x.png", folder / "images" / "alone@2x.png");
  registerCaches();
  open();
  select("images/tile.png");
  EXPECT_TRUE(std::ranges::contains(rows(), std::string{"  tile.png"}));
  EXPECT_FALSE(std::ranges::contains(rows(), std::string{"  tile@2x.png"}));
  EXPECT_TRUE(std::ranges::contains(rows(), std::string{"  alone@2x.png"}));
  EXPECT_TRUE(says("48 x 48 pixels, "));
  EXPECT_TRUE(says("; @2x: 96 x 96 pixels, "));
  // A change of either loads the pair again.
  fs::copy_file(assets / "icon-128.png", folder / "images" / "tile@2x.png", fs::copy_options::overwrite_existing);
  frame(1.1F);
  frame();
  EXPECT_TRUE(says("; @2x: 128 x 128 pixels, "));
  select("images/alone@2x.png");
  EXPECT_TRUE(says("96 x 96 pixels, "));
  EXPECT_FALSE(says("; @2x"));
}

TEST_F(AssetBrowserTest, AFontShowsSampleLinesInAScriptItHasOrTheTypedText) {
  registerCaches();
  open();
  select("fonts/inter.ttf");
  std::vector<const TextVisual*> lines;
  std::ranges::copy_if(texts(), std::back_inserter(lines), [](const TextVisual* t) { return t->text.contains("quick brown fox"); });
  ASSERT_EQ(lines.size(), 5U);
  EXPECT_LT(lines.front()->size, lines.back()->size);
  EXPECT_TRUE(lines.front()->font);
  EXPECT_TRUE(std::ranges::all_of(lines, [&](const TextVisual* t) { return t->font == lines.front()->font; }));

  select("fonts/hebrew.ttf");
  EXPECT_FALSE(says("quick brown fox"));
  EXPECT_TRUE(says("דג סקרן"));

  // A text typed into the field replaces the samples, for the next font too.
  flecs::entity field;
  dev::inspectorWindow(*ui).world().each([&](flecs::entity e, const TextField& f) {
    if (f.placeholder == "Type a sample text") {
      field = e;
    }
  });
  ASSERT_TRUE(field.is_valid());
  field.ensure<TextField>().text = "Hamburg";
  field.emit<TextChanged>();
  frame();
  frame();
  EXPECT_TRUE(says("Hamburg"));
  select("fonts/inter.ttf");
  EXPECT_TRUE(says("Hamburg"));
  EXPECT_FALSE(says("quick brown fox"));

  select("fonts/broken.otf");
  EXPECT_TRUE(says("cannot be read as a font"));
  EXPECT_FALSE(says("Hamburg"));
}

TEST_F(AssetBrowserTest, AJapaneseChineseAndKoreanFontShowsAllThree) {
  // The file has neither Latin letters nor a space.
  fs::copy_file(plum::testing_support::testAssets() / "fonts" / "NotoSansCJK-Regular.otf", folder / "fonts" / "cjk.otf");
  registerCaches();
  open();
  select("fonts/cjk.otf");
  EXPECT_FALSE(says("quick brown fox"));
  EXPECT_TRUE(says("日本語の文字、简体中文、한국어"));
}

// Copies a TrueType font with another character table: `count` characters from `first` on, and "A".
void copyWithCharacters(const fs::path& from, const fs::path& to, std::uint32_t first, std::uint32_t count) {
  std::ifstream in{from, std::ios::binary};
  std::string bytes{std::istreambuf_iterator<char>{in}, {}};
  const auto number = [](std::uint32_t value, int size) {
    std::string big;
    for (int shift = 8 * (size - 1); shift >= 0; shift -= 8) {
      big += static_cast<char>((value >> shift) & 0xFFU);
    }
    return big;
  };
  // One subtable for Windows, full Unicode (3, 10), of format 12: groups of first, last, glyph.
  const std::string table = number(0, 2) + number(1, 2) + number(3, 2) + number(10, 2) + number(12, 4) +  //
                            number(12, 2) + number(0, 2) + number(16 + 2 * 12, 4) + number(0, 4) + number(2, 4) +
                            number('A', 4) + number('A', 4) + number(1, 4) +  //
                            number(first, 4) + number(first + count - 1, 4) + number(2, 4);
  const std::size_t entry = bytes.find("cmap");  // tag, checksum, offset, length
  ASSERT_LT(entry, 12U + 16U * 64U);
  bytes.resize((bytes.size() + 3) / 4 * 4);
  bytes.replace(entry + 8, 8, number(static_cast<std::uint32_t>(bytes.size()), 4) + number(static_cast<std::uint32_t>(table.size()), 4));
  std::ofstream{to, std::ios::binary} << bytes << table;
}

TEST_F(AssetBrowserTest, AFontNoSampleFitsShowsItsFirstCharacters) {
  const fs::path hebrew = folder / "fonts" / "hebrew.ttf";
  copyWithCharacters(hebrew, folder / "fonts" / "icons.ttf", 0xE000, 3);
  copyWithCharacters(hebrew, folder / "fonts" / "many.ttf", 0xF0000, 60);
  registerCaches();
  open();
  select("fonts/icons.ttf");
  EXPECT_FALSE(says("quick brown fox"));
  EXPECT_TRUE(says("\uE000\uE001\uE002A")) << "ASCII last";
  select("fonts/many.ttf");
  EXPECT_TRUE(says("\U000F0000\U000F0001"));
  EXPECT_TRUE(says("\U000F0027"));
  EXPECT_FALSE(says("\U000F0028")) << "no more than 40";
}

TEST_F(AssetBrowserTest, ATextFileShowsItsStart) {
  registerCaches();
  std::string longText;
  for (int i = 1; i <= 300; ++i) {
    longText += "line " + std::to_string(i) + "\n";
  }
  write("card.plum", "\xEF\xBB\xBFnode(\"Card\",\r\n\tfit)\r\n");
  write("long.md", longText);
  write("data.bin", std::string_view{"PK\x03\x04\0\0", 6});
  write("empty.txt", "");
  open();
  select("card.plum");
  EXPECT_TRUE(says("node(\"Card\",\n    fit)"));
  EXPECT_FALSE(says("No preview"));
  EXPECT_FALSE(says("its start"));
  select("long.md");
  EXPECT_TRUE(says("line 1\n"));
  EXPECT_TRUE(says("line 200"));
  EXPECT_FALSE(says("line 201"));
  EXPECT_TRUE(says("its start"));
  select("data.bin");
  EXPECT_TRUE(says("No preview"));
  EXPECT_FALSE(says("line 1"));
  select("empty.txt");
  EXPECT_TRUE(says("An empty file"));
  // A change of the file shows.
  select("readme.txt");
  EXPECT_TRUE(says("hello"));
  write("readme.txt", "goodbye");
  frame(1.1F);
  frame();
  EXPECT_TRUE(says("goodbye"));
}

TEST_F(AssetBrowserTest, TextIsCutBetweenCharactersAndOnlyUtf8IsText) {
  write("umlauts", "aäöü");  // 1 + 3 x 2 bytes
  const auto start = [&](std::size_t bytes) { return dev::readTextStart(folder / "umlauts", bytes); };
  EXPECT_EQ(start(7)->text, "aäöü");
  EXPECT_FALSE(start(7)->cut);
  EXPECT_EQ(start(6)->text, "aäö");
  EXPECT_TRUE(start(6)->cut);
  EXPECT_EQ(start(5)->text, "aäö");
  EXPECT_EQ(start(4)->text, "aä");
  write("latin1", "caf\xE9 au lait");
  EXPECT_FALSE(dev::readTextStart(folder / "latin1").has_value());
  EXPECT_FALSE(dev::readTextStart(folder / "missing").has_value());
}

// The filter field and the menu of the tree.
class AssetFilterTest : public AssetBrowserTest {
 protected:
  void type(const std::string& text) {
    filterField().ensure<TextField>().text = text;
    filterField().emit<TextChanged>();
    frame();
    frame();
  }
  [[nodiscard]] flecs::entity filterField() const {
    flecs::entity field;
    dev::inspectorWindow(*ui).world().each([&](flecs::entity e, const TextField& f) {
      if (f.placeholder == "Filter files") {
        field = e;
      }
    });
    return field;
  }
  [[nodiscard]] bool paneSays(std::string_view text) const {
    std::vector<const TextVisual*> found;
    collect(filterField().parent(), found);
    return std::ranges::any_of(found, [text](const TextVisual* t) { return t->text.contains(text); });
  }
};

TEST_F(AssetFilterTest, TheFilterListsMatchesInAllFoldersAndTheirFolders) {
  registerCaches();
  write("images/more/Icon-small.png", "");
  open();
  ASSERT_THAT(rows(), ElementsAre("fonts", "images", "readme.txt"));
  type("ICON");
  EXPECT_THAT(rows(), ElementsAre("images", "  more", "    Icon-small.png", "  icon.png"));
  const flecs::entity tree = dev::assetTree(*ui);
  EXPECT_EQ(tree.get<TreeView>().expanded.size(), 2U);  // open down to the matches
  type("fonts/h");  // the path counts, so a folder's name lists what is in it
  EXPECT_THAT(rows(), ElementsAre("fonts", "  hebrew.ttf"));
  // A new file that matches shows at the next look.
  write("fonts/hand.ttf", "");
  frame(1.1F);
  EXPECT_THAT(rows(), ElementsAre("fonts", "  hand.ttf", "  hebrew.ttf"));
  // A folder closed by hand stays closed, until another text is typed.
  tree.emit<TreeToggled>({.key = tree.get<TreeView>().items[0].key, .expanded = false});
  frame();
  frame();
  EXPECT_TRUE(tree.get<TreeView>().expanded.empty());
  type("nothing like it");
  EXPECT_TRUE(rows().empty());
  EXPECT_TRUE(paneSays("No file has this"));
  type("");  // the folders open before are, and no others
  EXPECT_THAT(rows(), ElementsAre("fonts", "images", "readme.txt"));
  EXPECT_FALSE(paneSays("No file has this"));
}

TEST_F(AssetFilterTest, AFileSelectedFromCodeIsShownInSpiteOfTheFilter) {
  registerCaches();
  open();
  type("hebrew");
  select("fonts/hebrew.ttf");
  EXPECT_EQ(filterField().get<TextField>().text, "hebrew");
  select("images/icon.png");
  EXPECT_EQ(filterField().get<TextField>().text, "");
  EXPECT_TRUE(std::ranges::contains(rows(), std::string{"  icon.png"}));
}

TEST_F(AssetFilterTest, ALinkBackToAFolderAroundItIsNotSearched) {
  std::error_code error;
  fs::create_directory_symlink(folder, folder / "images" / "loop", error);
  if (error) {
    GTEST_SKIP() << "no links here: " << error.message();
  }
  registerCaches();
  open();
  type("readme");
  EXPECT_THAT(rows(), ElementsAre("readme.txt"));
}

TEST_F(AssetFilterTest, TheMenuCopiesTheFilesPath) {
  testing_support::FakeClipboard clipboard;
  registerCaches();
  dev::install(*ui, {.clipboard = &clipboard});
  open();
  select("images/icon.png");
  const flecs::entity tree = dev::assetTree(*ui);
  const auto item = std::ranges::find(tree.get<TreeView>().items, std::string{"broken.png"}, &TreeItem::label);
  ASSERT_NE(item, tree.get<TreeView>().items.end());
  const flecs::entity row = treeRow(tree, item->key);
  const glm::vec2 at = transformPoint(row.get<WorldTransform2D>().matrix, row.get<LayoutRect>().size * 0.5F);
  system.made.front()->pointerState = {.position = at, .inside = true};
  frame();
  system.made.front()->pointerState.secondaryPresses = {at};  // a right click selects the row
  frame();
  system.made.front()->pointerState.secondaryPresses.clear();
  frame();
  EXPECT_EQ(dev::selectedAsset(*ui), "images/broken.png");
  flecs::entity menu;
  dev::inspectorWindow(*ui).world().each([&](flecs::entity e, const ContextMenuState& m) {
    if (m.open) {
      menu = e;
    }
  });
  ASSERT_TRUE(menu.is_valid());
  ASSERT_EQ(menu.get<ContextMenu>().items.size(), 1U);
  EXPECT_EQ(menu.get<ContextMenu>().items[0].label, "Copy path");
  EXPECT_TRUE(menu.get<ContextMenu>().items[0].enabled);
  menu.emit<MenuChosen>({.index = 0, .path = {0}});
  EXPECT_EQ(clipboard.text, "images/broken.png");
}

TEST_F(AssetBrowserTest, TheSelectionAndFoldersAreKeptWhileDevModeIsOff) {
  registerCaches();
  open();
  select("images/icon.png");
  dev::setEnabled(*ui, false);
  frame();
  frame();
  EXPECT_FALSE(dev::assetTree(*ui).is_valid());
  EXPECT_EQ(injector->get<IImageCache*>()->loadedCount(), 0U) << "the preview's share went with the window";
  open();
  EXPECT_EQ(dev::selectedAsset(*ui), "images/icon.png");
  EXPECT_TRUE(std::ranges::contains(rows(), std::string{"  icon.png"}));
  EXPECT_TRUE(says("128 x 128 pixels"));
}

TEST_F(AssetBrowserTest, WithoutCachesThePanelSaysSo) {
  EXPECT_FALSE(assetRoot(*world).has_value());
  open();
  EXPECT_TRUE(rows().empty());
  EXPECT_TRUE(says("registers no image or font cache"));
  registerCaches();
  EXPECT_EQ(assetRoot(*world), folder);
}

}  // namespace

#endif
