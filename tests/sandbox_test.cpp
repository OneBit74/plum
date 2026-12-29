// SPDX-License-Identifier: MPL-2.0
// The sandbox itself (sandbox/scene.hpp) with a fake window, a mock renderer and a clock of
// its own: what its controls do, through the same input and the same "sandbox: ..." reports
// as the browser test (tools/web-interaction-test.mjs), in milliseconds and with every frame
// where the test wants it. What needs a real page (DOM events, paste, the page's copy for
// screen readers, localStorage, slow frames) stays in the browser test.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <flecs.h>
#include <fruit/fruit.h>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <glm/glm.hpp>

#include "plum/core/ids.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/assets/library_assets.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/dev/template_files.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/render/affine2d.hpp"
#include "fake_file_dialogs.hpp"
#include "fake_system_menu.hpp"
#include "fake_windows.hpp"
#include "mocks.hpp"
#include "own_textures.hpp"
#include "sandbox.hpp"
#include "scene.hpp"
#include "test_paths.hpp"

namespace {

using namespace plum;
using namespace plum::testing_support;
using ::testing::_;

constexpr float kFrame = 1.0F / 60.0F;
constexpr KeyModifiers kControl{.control = true};

fruit::Component<IFontCache, IImageCache> getCaches(IRenderer* renderer, AssetConfig* config) {
  return fruit::createComponent()
      .bindInstance(*renderer)
      .bindInstance(*config)
      .install(getFontCacheComponent)
      .install(getImageCacheComponent);
}

// The sandbox's assets are the source tree's here. What it has from libraries is beside the
// program on systems that ship it so (Windows, portable Linux programs): the source tree's too.
void findWordList() {
  constexpr std::string_view name = "words-thai";
  if (!std::ranges::contains(libraryAssets(), name, &LibraryAssets::name)) {
    plum::detail::addLibraryAssets(std::string{name}, std::filesystem::absolute(plum::testing_support::testWords()) / "thai");
  }
}

// Two images nobody fills; counts the pictures asked for.
class FakeOwnTextures : public sandbox::IOwnTextures {
 public:
  int shown{0};
  [[nodiscard]] ImageHandle film() const override { return ImageHandle::borrowed(ImageId{60}, {320, 180}); }
  [[nodiscard]] ImageHandle drawn() const override { return ImageHandle::borrowed(ImageId{61}, {128, 128}); }
  void showAt(double /*seconds*/) override { ++shown; }
};

class SandboxTest : public ::testing::Test {
 protected:
  void SetUp() override {
    findWordList();
    ON_CALL(renderer, addFont(_)).WillByDefault([this](std::shared_ptr<SlugFont> f) {
      fonts.push_back(std::move(f));
      return static_cast<FontId>(fonts.size() - 1);
    });
    ON_CALL(renderer, font(_)).WillByDefault([this](FontId id) { return indexOf(id) < fonts.size() ? fonts[indexOf(id)] : nullptr; });
    ON_CALL(renderer, addImage(_)).WillByDefault([](const ImageData&) { return ImageId{1}; });
    ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{1280, 720}));
    ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(1.0F));
    sandbox::onReport = [this](const std::string& line) { reports.push_back(line); };
    caches.emplace(getCaches, static_cast<IRenderer*>(&renderer), &config);
    ui.emplace(world, &clipboard);
    setShortcutStyle(world, ShortcutStyle::Standard);
    ui->setAccessibility(&access);
    ui->setFileDialogs(&dialogs);
    ui->setSettings(&settings, "window/main");
    scene.emplace(world, *ui,
                  sandbox::SceneServices{.images = caches->get<IImageCache*>(), .fonts = caches->get<IFontCache*>(), .settings = &settings, .access = &access, .clipboard = &clipboard, .renderer = &renderer, .address = &address, .ownTextures = &ownTextures});
    window.pointerState.inside = true;
    frames(4);
  }
  void TearDown() override {
    scene.reset();
    sandbox::onReport = {};
    sandbox::uiSystem = nullptr;
  }

  // One frame, drawn too; the events of the window are over after it.
  void frame() {
    seconds += kFrame;
    scene->update(window, seconds, renderer);
    ui->draw(scene->root(), renderer);
    window.events.clear();
    window.pointerState.buttonEvents.clear();
    window.pointerState.secondaryPresses.clear();
    window.pointerState.middleEvents.clear();
    window.pointerState.wheel = {};
  }
  void frames(int count) {
    for (int i = 0; i < count; ++i) {
      frame();
    }
  }

  // The next report matching `pattern` (from its start), running up to `wait` seconds of the
  // test's clock for it. Reports before it are passed over.
  std::smatch expectReport(const std::string& pattern, float wait = 3.0F) {
    const std::regex wanted{pattern};
    for (float until = seconds + wait;;) {
      for (; next < reports.size(); ++next) {
        if (std::smatch match; std::regex_search(reports[next], match, wanted, std::regex_constants::match_continuous)) {
          ++next;
          return match;
        }
      }
      if (seconds >= until) {
        std::string last;
        for (std::size_t i = reports.size() - std::min<std::size_t>(reports.size(), 8); i < reports.size(); ++i) {
          last += "\n  " + reports[i];
        }
        ADD_FAILURE() << "no report matching " << pattern << "; the last ones:" << last;
        return {};
      }
      frame();
    }
  }
  bool reported(const std::string& pattern) const {
    const std::regex wanted{pattern};
    return std::ranges::any_of(reports, [&](const std::string& line) { return std::regex_search(line, wanted); });
  }

  // Where the control with the Anchor `name` is now, `from` its middle (in halves of its size).
  glm::vec2 at(const std::string& name, glm::vec2 from = {0.0F, 0.0F}) {
    std::optional<glm::vec2> found;
    world.each([&](flecs::entity self, const sandbox::Anchor& anchor, const WorldTransform2D& placed) {
      if (const std::optional<glm::vec2> size = seenSize(self); size && anchor.name == name) {
        found = transformPoint(placed.matrix, *size * (glm::vec2{0.5F} + (from * 0.5F)));
      }
    });
    EXPECT_TRUE(found) << "no anchor " << name;
    return found.value_or(glm::vec2{0.0F});
  }
  // The same for the Inspector's parts, which live in its own world: where they were reported.
  glm::vec2 inspectorAt(const std::string& name) {
    for (int waited = 0; waited < 60; ++waited) {
      for (std::size_t i = reports.size(); i-- > 0;) {
        std::smatch match;
        if (std::regex_match(reports[i], match, std::regex{"anchor Inspector" + name + " (\\S+) (\\S+) \\S+ \\S+"})) {
          return {std::stof(match[1]), std::stof(match[2])};
        }
      }
      frame();
    }
    ADD_FAILURE() << "the Inspector's " << name << " was not reported";
    return {};
  }

  void move(glm::vec2 to) {
    window.pointerState.position = to;
    frame();
  }
  void button(bool down) {
    window.pointerState.primaryDown = down;
    window.pointerState.buttonEvents.push_back({down, window.pointerState.position, window.pointerState.modifiers});
    frame();
  }
  void click(glm::vec2 where) {
    move(where);
    button(true);
    button(false);
    frame();
  }
  void click(const std::string& name) { click(at(name)); }
  void drag(glm::vec2 from, glm::vec2 to, int steps = 6) {
    move(from);
    button(true);
    for (int i = 1; i <= steps; ++i) {
      move(from + ((to - from) * (static_cast<float>(i) / static_cast<float>(steps))));
    }
    button(false);
    frame();
  }
  void rightClick(glm::vec2 where) {
    move(where);
    window.pointerState.secondaryPresses.push_back(where);
    frames(2);
  }
  void wheel(glm::vec2 where, float steps, KeyModifiers modifiers = {}) {
    move(where);
    window.pointerState.wheel = {0.0F, steps};
    window.pointerState.modifiers = modifiers;
    frame();
    window.pointerState.modifiers = {};
    frame();
  }
  void press(Key key, KeyModifiers modifiers = {}, int times = 1) {
    for (int i = 0; i < times; ++i) {
      window.events = {KeyEvent{.key = key, .action = KeyAction::Press, .modifiers = modifiers}};
      frame();
      window.events = {KeyEvent{.key = key, .action = KeyAction::Release, .modifiers = modifiers}};
      frame();
    }
  }
  void type(const std::u32string& text) {
    for (const char32_t c : text) {
      window.events = {TextEvent{c}};
      frame();
    }
  }
  // The first tab of the Widgets window, which the Gallery covers in part until it is raised.
  void focusWidgetTabs() {
    click("CopiesField");
    click(at("WidgetTabs", {-1.0F, -1.0F}) + glm::vec2{30, 14});
  }
  // The Gallery's page `down` steps below the first, its tab bar focused.
  void galleryPage(int down, const std::string& name) {
    click(at("GalleryTabs", {-1.0F, -1.0F}) + glm::vec2{25, 12});
    press(Key::Down, {}, down);
    expectReport("gallery " + name + "$");
  }
  // The Inspector, opened by the Settings window's switch, with what is under `picked` selected.
  void inspect(glm::vec2 picked) {
    click("DevModeToggle");
    expectReport("dev mode on$");
    frames(3);
    click(picked);
    expectReport("inspector selected .*#\\d+");
    frames(3);
  }

  ::testing::NiceMock<MockRenderer> renderer;
  AssetConfig config{.root = plum::testing_support::testAssets(), .imagesInBackground = false};
  std::vector<std::shared_ptr<SlugFont>> fonts;
  std::optional<fruit::Injector<IFontCache, IImageCache>> caches;
  FakeFileDialogs dialogs;
  FakeClipboard clipboard;
  FakePageAddress address;
  FakeOwnTextures ownTextures;
  FakeAccess access;
  FakeWindow window{{.title = "sandbox", .width = 1280, .height = 720}, 1.0F};
  SettingsStore settings;
  std::vector<std::string> reports;
  std::size_t next{0};
  float seconds{0.0F};
  flecs::world world;
  std::optional<UiSystem> ui;
  std::optional<sandbox::Scene> scene;
};

TEST_F(SandboxTest, AClickClicksAndSoDoesOneShorterThanAFrame) {
  click("OK");
  expectReport("OK clicked 1x");
  window.pointerState.buttonEvents = {{true, at("OK"), {}}, {false, at("OK"), {}}};
  frame();
  expectReport("OK clicked 2x");
}

TEST_F(SandboxTest, EnterSubmitsATextField) {
  click("NameField");
  type(U"hi");
  press(Key::Enter);
  expectReport("Name submitted \"hi\"");
}

TEST_F(SandboxTest, AnInputMethodsClauseIsReported) {
  click("NameField");
  window.events = {CompositionEvent{.text = "abc", .caret = 3, .clauseStart = 1, .clauseEnd = 3}};
  frame();
  expectReport("composing \"abc\", clause \"bc\"$");
  window.events = {CompositionEvent{"abc", 3}};
  frame();
  expectReport("composing \"abc\"$");
  window.events = {CompositionEvent{}};
  frame();
}

TEST_F(SandboxTest, ADropdownPicksByKeyAndTheChangeCanBeUndone) {
  click("QualityDropdown");
  press(Key::Down);
  press(Key::Enter);
  expectReport("quality High");
  click("UndoButton");
  expectReport("undo Quality, volume 50, quality 1");
  click("RedoButton");
  expectReport("redo Quality, volume 50, quality 2");
}

TEST_F(SandboxTest, TheColorPickerSetsTheThemesAccent) {
  const glm::vec2 corner = at("AccentPicker", {-1.0F, -1.0F});
  drag(corner + glm::vec2{120, 20}, corner + glm::vec2{30, 100});
  expectReport("accent #[0-9A-F]{6}");
}

TEST_F(SandboxTest, ARowDroppedOnAnotherReordersTheList) {
  drag(at("row1"), at("row3", {0.0F, 0.5F}));
  expectReport("rows Row 2,Row 3,Row 1,Row 4");
}

TEST_F(SandboxTest, ARowsContextMenuSkipsWhatIsDisabled) {
  rightClick(at("row3"));
  press(Key::Down, {}, 3);  // top, bottom, past the disabled Rename to the first
  press(Key::Enter);
  expectReport("menu Move to top on Row \\d+");
}

TEST_F(SandboxTest, ANumberFieldStepsByItsButtonAndByADragOnItsNumber) {
  click(at("CopiesField", {1.0F, 0.0F}) - glm::vec2{10, 0});
  expectReport("copies 2$");
  drag(at("CopiesField"), at("CopiesField") + glm::vec2{24, 0});
  expectReport("copies 7$");
}

TEST_F(SandboxTest, TabsSwitchAndMoveByKeys) {
  focusWidgetTabs();
  press(Key::Right);
  expectReport("tab Progress");
  press(Key::Right);
  expectReport("tab Lists");
  press(Key::Left, {.shift = true, .control = true});
  expectReport("tab Lists moved to 1");
  press(Key::Right, {.shift = true, .control = true});
  expectReport("tab Lists moved to 2");
}

TEST_F(SandboxTest, FilesDroppedOnTheFilesWindowAreNamed) {
  click("FilesButton");
  expectReport("files window opened$");
  frames(3);
  const auto drop = [this](const std::string& area, std::vector<std::filesystem::path> paths) {
    window.pointerState.fileDrops.push_back({.paths = std::move(paths), .position = at(area)});
    frame();
    window.pointerState.fileDrops.clear();
  };
  drop("DropAnything", {"/x/notes.txt", "/x/a folder"});
  expectReport("files dropped notes\\.txt, a folder$");
  drop("DropPictures", {"/x/notes.txt", "/x/cat.PNG"});
  expectReport("files dropped cat\\.PNG without notes\\.txt$");
  click("FilesClose");
  expectReport("files window closed$");
  click("FilesButton");  // and again
  expectReport("files window opened$");
}

// A UI in a texture, used where its image is: in the middle of a stage, turned.
TEST_F(SandboxTest, TheTurnedScreenTakesThePointerTheWheelAndKeys) {
  ON_CALL(renderer, addTextureSurface(_)).WillByDefault(::testing::Return(TextureSurface{.surface = SurfaceId{5}, .image = ImageId{50}}));
  click("ScreenOpen");
  expectReport("screen window opened$");
  frames(3);
  // Where a control in the texture is in the window.
  const auto onScreen = [this](const std::string& name) {
    glm::mat3 shown{1.0F};
    world.each([&](flecs::entity entity, const ShowsUiTexture&, const WorldTransform2D& placed) {
      shown = entity.has<Interactive>() ? placed.matrix : shown;
    });
    return transformPoint(shown, at(name) - (glm::vec2{220, 130} * 0.5F));
  };
  drag(at("ScreenTurn"), at("ScreenTurn", {0.8F, 0.0F}));
  click(onScreen("ScreenButton"));
  expectReport("screen pressed 1$");
  click(onScreen("ScreenField"));
  type(U"hi");
  press(Key::Enter);
  expectReport("screen says \"hi\"$");
  const auto offset = [this] {
    float found = 0.0F;
    world.each([&](const sandbox::Anchor& anchor, const ScrollState& scroll) {
      found = anchor.name == "ScreenList" ? scroll.offset.y : found;
    });
    return found;
  };
  EXPECT_EQ(offset(), 0.0F);
  wheel(onScreen("ScreenList"), -1.0F);
  frames(20);
  EXPECT_GT(offset(), 0.0F);
  click("ScreenClose");
  expectReport("screen window closed$");
  frames(2);
  EXPECT_EQ(world.count<UiTexture>(), 0);
}

// Textures of the program's own: new pixels only while the film plays and the window is open.
TEST_F(SandboxTest, ThePictureWindowPlaysAndPausesItsFilm) {
  click("PictureOpen");
  expectReport("picture window opened$");
  frames(3);
  const auto shownIn = [this](int count) {
    const int before = ownTextures.shown;
    frames(count);
    return ownTextures.shown - before;
  };
  EXPECT_GT(shownIn(30), 5);
  EXPECT_CALL(renderer, drawImage(_)).Times(::testing::AnyNumber());
  EXPECT_CALL(renderer, drawImage(::testing::Field(&Image::image, ImageId{60}))).Times(::testing::AtLeast(2));
  EXPECT_CALL(renderer, drawImage(::testing::Field(&Image::image, ImageId{61}))).Times(::testing::AtLeast(1));
  ui->draw(scene->root(), renderer);
  ::testing::Mock::VerifyAndClearExpectations(&renderer);
  click("PicturePlay");
  expectReport("picture paused$");
  EXPECT_EQ(shownIn(30), 0);
  click("PicturePlay");
  expectReport("picture plays$");
  EXPECT_GT(shownIn(30), 5);
  click("PictureClose");
  expectReport("picture window closed$");
  frames(2);
  EXPECT_EQ(shownIn(30), 0);
}

// With a worker, as in the program.
class SandboxLoadingTest : public SandboxTest {
 protected:
  SandboxLoadingTest() { config.imagesInBackground = true; }
};

TEST_F(SandboxLoadingTest, ALargePictureLoadsWhileTheFilmGoesOn) {
  click("PictureOpen");
  expectReport("picture window opened$");
  click("PictureLoad");
  expectReport("large picture 4000x3000 loading$");
  const int before = ownTextures.shown;
  int drawn = 0;
  // The worker takes real time, which the test's clock does not follow.
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(60);
  while (!reported("large picture loaded$") && !reported("large picture missing$") && std::chrono::steady_clock::now() < end) {
    frame();
    ++drawn;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  expectReport("large picture loaded$");
  EXPECT_GT(drawn, 5);
  EXPECT_GT(ownTextures.shown, before);
}

// The Inspector calls a component "not described" when the sandbox forgot to describe it.
TEST_F(SandboxTest, ItsComponentsAreDescribedForTheInspector) {
  click("PictureOpen");
  expectReport("picture window opened$");
  frames(3);
  std::set<std::string> undescribed;
  std::set<std::string> described;
  const auto look = [&](const auto& self, flecs::entity entity) -> void {
    entity.each([&](flecs::id id) {
      if (id.is_pair() || !id.entity().has<flecs::Component>()) {
        return;
      }
      const std::string path = id.entity().path("::", "").c_str();
      if (!path.starts_with("flecs::")) {
        (componentRole(id.entity()) ? described : undescribed).insert(path);
      }
    });
    entity.children([&](flecs::entity child) { self(self, child); });
  };
  look(look, scene->root());
  EXPECT_THAT(undescribed, ::testing::IsEmpty());
  EXPECT_THAT(described, ::testing::Contains(::testing::EndsWith("Playhead")));

  EXPECT_EQ(componentRole(world.component<sandbox::Anchor>()), ComponentRole::Internal);
  EXPECT_EQ(componentRole(world.component<sandbox::Home>()), ComponentRole::Editable);
  EXPECT_EQ(fieldsOf(world.component<sandbox::Home>()).size(), 1U);
}

TEST_F(SandboxTest, TheFilesWindowOpensTheSystemsDialogs) {
  click("FilesButton");
  frames(3);
  click("FilesOpen");
  EXPECT_EQ(dialogs.asked, FileDialogKind::Open);
  click("FilesFolder");  // one at a time
  expectReport("files folder busy$");
  dialogs.choose({"/x/notes.txt"});
  expectReport("files open notes\\.txt$");
  click("FilesPictures");
  EXPECT_EQ(dialogs.asked, FileDialogKind::OpenSeveral);
  EXPECT_EQ(dialogs.askedFor.filters.size(), 2U);
  dialogs.choose({"/x/a.png", "/x/b.jpg"});
  expectReport("files pictures a\\.png, b\\.jpg$");
  click("FilesFolder");
  dialogs.cancel();
  expectReport("files folder cancelled$");

  click("FilesSave");
  EXPECT_EQ(dialogs.askedFor.suggestedName, "status.txt");
  const std::filesystem::path file = std::filesystem::path{::testing::TempDir()} / "plum sandbox status.txt";
  dialogs.choose({file});
  expectReport("files save plum sandbox status\\.txt$");
  EXPECT_EQ(std::filesystem::file_size(file), std::string_view{"Cancelled."}.size());
  std::filesystem::remove(file);
  click("FilesSave");
  dialogs.choose({"/no such folder/a.txt"});
  expectReport("files save failed$");
}

class SandboxTreeTest : public SandboxTest {
 protected:
  void SetUp() override {
    SandboxTest::SetUp();
    focusWidgetTabs();
    press(Key::Right, {}, 3);
    expectReport("tab Tree");
    press(Key::Tab);
  }
};

TEST_F(SandboxTreeTest, KeysReachLazilyLoadedItemsAndTenThousandRows) {
  press(Key::Down);
  expectReport("tree selected main\\.cpp");
  press(Key::End);
  expectReport("tree selected README\\.md");
  press(Key::Up);
  expectReport("tree selected Downloads");
  press(Key::Right);
  expectReport("tree expanded Downloads");
  press(Key::Right);
  expectReport("tree selected photo\\.png");
  press(Key::Enter);
  expectReport("tree opened photo\\.png");
  press(Key::Left);
  press(Key::Up);
  expectReport("tree selected Numbers");
  press(Key::Right);
  expectReport("tree expanded Numbers");
  press(Key::Down);
  expectReport("tree selected Number 0$");
  press(Key::End);
  expectReport("tree selected README\\.md");
}

TEST_F(SandboxTreeTest, ASelectionFromCodeScrollsThereAndRowsThereTakeClicks) {
  press(Key::Down);
  press(Key::End);
  press(Key::Up, {}, 2);
  expectReport("tree selected Numbers");
  press(Key::Right);
  expectReport("tree expanded Numbers");
  press(Key::Home);
  click("TreeGoToReadme");
  expectReport("tree selected from code README\\.md");
  frames(120);  // the smooth scroll
  click(at("FileTreeView", {0.0F, 1.0F}) - glm::vec2{0, 30});
  expectReport("tree selected (Number 99\\d\\d|Downloads)$");
}

TEST_F(SandboxTreeTest, OpenFoldersAndWhatIsChosenAreSaved) {
  press(Key::Down);
  press(Key::End);
  press(Key::Up, {}, 2);
  press(Key::Right);
  expectReport("tree expanded Numbers");
  frame();
  EXPECT_THAT(settings.value("widgets/file tree/expanded").value_or(""), ::testing::HasSubstr("1,"));
  EXPECT_NE(settings.value("widgets/file tree/current").value_or(""), "");
}

TEST_F(SandboxTreeTest, ARowDraggedOntoAnotherMoves) {
  const glm::vec2 top = at("FileTreeView", {0.0F, -1.0F});
  drag(top + glm::vec2{0, 30}, at("FileTreeView", {0.0F, 1.0F}) - glm::vec2{0, 20}, 8);
  expectReport("tree moved main\\.cpp (before|after|into) ");
}

TEST_F(SandboxTreeTest, SeveralFilesAreSelectedAndMovedByKeys) {
  press(Key::Down);
  expectReport("tree selected main\\.cpp");
  press(Key::Right, {.alt = true});
  EXPECT_FALSE(reported("tree moved")) << "nothing before it";
  press(Key::Down, {.shift = true});
  expectReport("tree selected 2 items");
  press(Key::Left, {.alt = true});
  expectReport("tree moved 2 items after src");
  press(Key::Down, {.alt = true});
  expectReport("tree moved 2 items after docs");
}

TEST_F(SandboxTest, SettingsControlsFollowClicksAndKeys) {
  click("SoundCheckbox");
  expectReport("sound off");
  click("VsyncToggle");
  expectReport("vsync on");
  press(Key::Space);
  expectReport("vsync off");
  click(at("DetailRadio", {-1.0F, 0.0F}) + glm::vec2{8, 0});
  expectReport("detail Low$");
  press(Key::Right);
  expectReport("detail Mid$");
}

TEST_F(SandboxTest, AModalDialogBlocksTheWindowBehindItUntilAnswered) {
  click("SoundCheckbox");
  expectReport("sound off");
  click("ResetButton");
  frames(2);
  click("SoundCheckbox");  // behind the dialog
  click("ResetConfirm");
  expectReport("settings reset \\(sound was off\\)");
  click("ResetButton");
  frames(2);
  press(Key::Escape);
  expectReport("reset cancelled \\(escape\\)");
  click("SoundCheckbox");
  expectReport("sound off");
}

TEST_F(SandboxTest, ACheckboxFollowsTheStateASubmenuSets) {
  click("SoundCheckbox");
  expectReport("sound off");
  rightClick(at("SoundCheckbox"));
  press(Key::Down);
  press(Key::Right);
  press(Key::Enter);
  expectReport("sound on \\(menu\\)");
  click("SoundCheckbox");
  expectReport("sound off");
}

TEST_F(SandboxTest, TheZoomPadPansByWheelAndZoomsWithControl) {
  wheel(at("GalleryZoomPad"), -1.0F);
  expectReport("zoom pad panned");
  wheel(at("GalleryZoomPad"), 1.0F, kControl);
  const std::smatch zoom = expectReport("zoom pad (\\d+)%");
  ASSERT_FALSE(zoom.empty());
  EXPECT_GT(std::stoi(zoom[1]), 100);
}

TEST_F(SandboxTest, AStatusLineIsALiveRegionThatChanges) {
  galleryPage(7, "Screen reader");
  click("AccessSave");
  expectReport("accessibility status \"Saved 1\"");
  click("AccessSave");
  expectReport("accessibility status \"Saved 2\"");
}

TEST_F(SandboxTest, TheScreenReaderPageTellsWhereTheCaretStands) {
  galleryPage(7, "Screen reader");
  frames(3);
  click(at("AccessText", {-0.9F, -0.8F}));
  press(Key::Home, kControl);
  expectReport("accessibility caret line 1 of \\d+, at \"R\"");
  press(Key::End, kControl);
  expectReport("accessibility caret line (\\d+) of \\1, at end of the line");
}

TEST_F(SandboxTest, AListScrollsByPagesAsAScreenReaderAsks) {
  galleryPage(7, "Screen reader");
  frames(3);
  click("AccessPage");
  const std::smatch first = expectReport("accessibility list to (\\d+) of (\\d+)");
  ASSERT_FALSE(first.empty());
  EXPECT_GT(std::stoi(first[1]), 0);
  EXPECT_GT(std::stoi(first[2]), 10000);
  click("AccessPage");
  EXPECT_GT(std::stoi(expectReport("accessibility list to (\\d+) of")[1]), std::stoi(first[1]));
}

TEST_F(SandboxTest, TheSmallTextSizesFitTheTextPage) {
  galleryPage(3, "Text");
  frame();
  const glm::vec2 end = at("TextSizes", {1.0F, 1.0F});
  const glm::vec2 page = at("GalleryTabs", {1.0F, 1.0F});
  EXPECT_LE(end.x, page.x);
  EXPECT_LE(end.y, page.y);
}

TEST_F(SandboxTest, ErasingARightToLeftTitleTakesItsControlsAlong) {
  galleryPage(3, "Text");
  frame();
  click("TextIsolated");
  press(Key::Home);
  press(Key::Delete, {}, 6);
  press(Key::Enter);
  expectReport("isolated \"\u2067\\.\u2069: 9 pages\"$");
  press(Key::Delete);  // the full stop, and what was around it
  press(Key::Enter);
  expectReport("isolated \": 9 pages\"$");
}

TEST_F(SandboxTest, TextsStartOnTheSideOfTheirDirection) {
  galleryPage(3, "Text");
  frame();
  EXPECT_LE(at("TextRightToLeft", {1.0F, 1.0F}).y, at("GalleryTabs", {1.0F, 1.0F}).y);
  const auto startOf = [this](std::string_view wanted) {
    float x = -1.0F;
    world.each([&](flecs::entity e, const TextVisual& text) {
      if (text.text == wanted) {
        x = textAreas(e).at(0).min.x;
      }
    });
    return x;
  };
  EXPECT_NEAR(startOf("Start"), 0.0F, 0.01F);
  EXPECT_GT(startOf("End"), 20.0F);
  click("TextRightToLeft");
  expectReport("text direction right to left$");
  frame();
  EXPECT_GT(startOf("Start"), 20.0F);
  EXPECT_NEAR(startOf("End"), 0.0F, 0.01F);
}

TEST_F(SandboxTest, PathsAreClickedWhereTheyAreDrawn) {
  galleryPage(9, "Paths");
  frame();
  const glm::vec2 canvas = at("PathsCanvas", {-1.0F, -1.0F});
  click(canvas + glm::vec2{149, 38});  // the zigzag's first stroke
  expectReport("paths clicked zigzag$");
  click(canvas + glm::vec2{170, 115});
  expectReport("paths clicked blob$");
  click(canvas + glm::vec2{228, 110});
  expectReport("paths clicked text$");
  click(canvas + glm::vec2{205, 20});  // within the zigzag's bounds, beside it
  click(canvas + glm::vec2{12, 120});  // a handle, on the curve's end
  EXPECT_EQ(std::ranges::count_if(reports, [](const std::string& line) { return line.contains("paths clicked"); }), 3);
}

TEST_F(SandboxTest, ADrawingInARowTakesTheRoomOfItsPath) {
  galleryPage(9, "Paths");
  frame();
  const auto width = [this] { return at("PathsStar", {1.0F, 0.0F}).x - at("PathsStar", {-1.0F, 0.0F}).x; };
  const float small = width();
  EXPECT_LE(at("PathsStar", {1.0F, 0.0F}).x, at("PathsCanvas", {1.0F, 0.0F}).x);
  click("PathsStar");
  expectReport("paths star large$");
  frame();
  EXPECT_NEAR(width() / small, 22.0F / 14.0F, 0.05F);
  EXPECT_LE(at("PathsStar", {1.0F, 0.0F}).x, at("PathsCanvas", {1.0F, 0.0F}).x);
}

TEST_F(SandboxTest, TheAddressHasTheGallerysPage) {
  galleryPage(3, "Text");
  EXPECT_EQ(address.fragment(), "Text");
  const std::size_t visited = address.history.size();
  address.goBack();
  expectReport("gallery at Shapes$");
  frame();
  EXPECT_EQ(address.history.size(), visited - 1) << "going back is no new entry";
  // Someone's link to what is not there.
  address.changed("../../etc");
  frame();
  EXPECT_EQ(address.fragment(), "Shapes");
}

TEST_F(SandboxTest, CodeIsCopiedAndColoredWhileTyping) {
  galleryPage(14, "Code");
  frame();
  click("CodeToRead");
  press(Key::A, {.control = true});
  press(Key::C, {.control = true});
  EXPECT_EQ(clipboard.text, "int twice(int x) {\n  return 2 * x;\n}");
  click(at("CodeToEdit", {-1.0F, -1.0F}) + glm::vec2{9.0F, 12.0F});
  press(Key::Home);
  type(U"int ");
  expectReport("code with 3 keywords$");
}

TEST_F(SandboxTest, TextsWithAFontOfTheirOwnHaveItLoaded) {
  galleryPage(3, "Text");
  frame();
  const auto ascender = [](const FontHandle& font) { return font.font() != nullptr ? font.font()->metrics().ascender : 0.0F; };
  int found = 0;
  world.each([&](flecs::entity, const TextVisual& text) {
    if (text.fontPath == "fonts/NotoSansHebrew-Regular.ttf") {
      ++found;
      EXPECT_GT(ascender(text.font), 1.0F) << "Inter's is lower";
    }
    for (const TextSpan& span : text.spans) {
      if (!span.fontPath.empty()) {
        ++found;
        EXPECT_GT(ascender(span.font), 1.0F);
      }
    }
  });
  EXPECT_EQ(found, 2);
}

TEST_F(SandboxTest, LinksInATextOpenAPageOrTheAboutBox) {
  galleryPage(3, "Text");
  frame();
  click(at("TextLinks", {-1.0F, 0.0F}) + glm::vec2{70.0F, 0.0F});
  expectReport("link https://example.com/$");
  click(at("TextLinks", {-1.0F, 0.0F}) + glm::vec2{170.0F, 0.0F});
  expectReport("link sandbox:about$");
  frame();
  press(Key::Escape);
  expectReport("about closed \\(escape\\)$");
}

TEST_F(SandboxTest, ThaiBreaksBetweenItsWordsWhileTheListIsLoaded) {
  galleryPage(3, "Text");
  frame();
  // Pieces of the shown text no line breaks in: words, or all between two spaces.
  const auto pieces = [this] {
    std::size_t count = 0;
    world.each([&](const sandbox::Anchor& anchor, const TextVisual& text) {
      if (anchor.name == "ThaiText") {
        count = text.font.font()->shape(text.text)->pieces.size();
      }
    });
    return count;
  };
  EXPECT_EQ(pieces(), 16U);
  click("ThaiWords");
  expectReport("Thai words unloaded$");
  frame();
  EXPECT_EQ(pieces(), 3U);
  click("ThaiWords");
  expectReport("Thai words loaded$");
  EXPECT_EQ(pieces(), 16U);
}

TEST_F(SandboxTest, TextWithoutSpacesWrapsInTheBoxTheGripNarrows) {
  galleryPage(3, "Text");
  frame();
  const float before = at("WrappedText", {1.0F, 1.0F}).y - at("WrappedText", {1.0F, -1.0F}).y;
  const auto styledHeight = [this] { return at("StyledText", {1.0F, 1.0F}).y - at("StyledText", {1.0F, -1.0F}).y; };
  const float styledBefore = styledHeight();
  // "Parts of a text: colored": the part is behind the middle of the first line.
  click(at("StyledText", {-1.0F, -1.0F}) + glm::vec2{4.0F, 8.0F});
  expectReport("text part \"\"$");
  click(at("StyledText", {-1.0F, -1.0F}) + glm::vec2{130.0F, 8.0F});
  expectReport("text part \"colored\"$");
  const auto marks = [this] {
    int count = 0;
    world.each([&](flecs::entity label, const sandbox::Anchor& anchor) {
      if (anchor.name == "StyledText") {
        label.children([&](flecs::entity child) { count += child.has<BoxVisual>() ? 1 : 0; });
      }
    });
    return count;
  };
  EXPECT_EQ(marks(), 1);
  click(at("StyledText", {-1.0F, -1.0F}) + glm::vec2{4.0F, 8.0F});
  expectReport("text part \"\"$");
  EXPECT_EQ(marks(), 0);
  const glm::vec2 grip = at("WrappedText", {1.0F, 1.0F}) - glm::vec2{5.0F, 5.0F};
  drag(grip, grip - glm::vec2{100.0F, 0.0F});
  expectReport("wrapped text 150 wide");
  frame();
  EXPECT_GT(at("WrappedText", {1.0F, 1.0F}).y - at("WrappedText", {1.0F, -1.0F}).y, before + 10.0F);
  EXPECT_GT(styledHeight(), styledBefore + 10.0F);  // its parts wrap with it
  EXPECT_LE(at("TextSizes", {1.0F, 1.0F}).y, at("GalleryTabs", {1.0F, 1.0F}).y);
}

TEST_F(SandboxTest, ThePointerShapesFitTheLayoutPage) {
  galleryPage(5, "Layout");
  frame();
  const glm::vec2 end = at("PointerShapes", {1.0F, 1.0F});
  const glm::vec2 page = at("GalleryTabs", {1.0F, 1.0F});
  EXPECT_LE(end.x, page.x);
  EXPECT_LE(end.y + 12.0F, page.y);  // the turned one sticks out of the row
  click(at("PointerShapes", {-1.0F, 0.0F}) + glm::vec2{8, 0});
  expectReport("pointer hand$");
}

TEST_F(SandboxTest, TheImageForFineScreensFitsTheShapesPage) {
  galleryPage(2, "Shapes");
  frame();
  EXPECT_EQ(at("DensityImage", {1.0F, 1.0F}) - at("DensityImage", {-1.0F, -1.0F}), glm::vec2(48, 48));
  EXPECT_LE(at("DensityImage", {1.0F, 1.0F}).y, at("GalleryTabs", {1.0F, 1.0F}).y);
}

TEST_F(SandboxTest, TheShapesPageTellsHowColorsMix) {
  galleryPage(2, "Shapes");
  frame();
  EXPECT_LE(at("BlendedDiscs", {1.0F, 1.0F}).x, at("GalleryTabs", {1.0F, 1.0F}).x);
  click("BlendedDiscs");
  expectReport("color blending srgb$");
}

TEST_F(SandboxTest, AvatarsAreClickedWithinTheirRoundedCorners) {
  galleryPage(2, "Shapes");
  frame();
  const std::size_t before = reports.size();
  click(at("AvatarRound", {-0.9F, -0.9F}));
  frames(2);
  EXPECT_TRUE(std::ranges::none_of(reports.begin() + static_cast<std::ptrdiff_t>(before), reports.end(),
                                   [](const std::string& line) { return line.starts_with("avatar"); }));
  click(at("AvatarSoft", {-0.8F, -0.8F}));
  expectReport("avatar Soft$");
}

TEST_F(SandboxTest, TheQuiltsCopiesChangeWithAClick) {
  galleryPage(2, "Shapes");
  frame();
  EXPECT_LE(at("QuiltFrame", {1.0F, 1.0F}).x, at("GalleryTabs", {1.0F, 1.0F}).x);
  for (const char* const kind : {"repeat", "stretch", "round"}) {
    click("QuiltFrame");
    expectReport(std::string{"quilt "} + kind + "$");
  }
}

TEST_F(SandboxTest, TheSlicedFrameIsResizedByItsGrip) {
  galleryPage(2, "Shapes");
  frame();
  const glm::vec2 end = at("SlicedFrame", {1.0F, 1.0F});
  const glm::vec2 page = at("GalleryTabs", {1.0F, 1.0F});
  EXPECT_LE(end.x + 34.0F, page.x);  // room to grow to its largest
  EXPECT_LE(end.y + 10.0F, page.y);
  drag(end - glm::vec2{6, 6}, end + glm::vec2{14, 2}, 4);
  expectReport("sliced frame 150 x 58$");
}

TEST_F(SandboxTest, TheBallMovesByTweenAndKeyframes) {
  galleryPage(8, "Animation");
  frame();
  EXPECT_LE(at("AnimationSpinner", {1.0F, 1.0F}).x, at("GalleryTabs", {1.0F, 1.0F}).x);
  click("AnimationStops");
  expectReport("animation keyframes$");
  expectReport("animation keyframes finished$");
  click("AnimationTween");
  expectReport("animation tween finished$");
}

TEST_F(SandboxTest, NothingAsksForFramesWithoutDemoMotion) {
  // Whether frames are asked for all the time, once what a click began is over.
  const auto draws = [this] {
    frames(240);
    (void)UiSystem::nextFrameIn(world);
    int asked = 0;
    for (int i = 0; i < 20; ++i) {
      frame();
      asked += UiSystem::nextFrameIn(world) < 0.1F ? 1 : 0;
    }
    return asked > 10;  // (a line of numbers asks for one a second)
  };
  galleryPage(8, "Animation");
  EXPECT_TRUE(draws());
  click("DemoMotion");
  expectReport("demo motion off$");
  EXPECT_FALSE(draws()) << "Animation";
  click("AnimationSpinner");  // by hand it turns all the same
  expectReport("animation spinner running$");
  EXPECT_TRUE(draws());
  click("AnimationSpinner");
  expectReport("animation spinner paused$");
  EXPECT_FALSE(draws());
  const std::vector<std::string> pages = {
      "Scrolling", "Drag & drop", "Shapes", "Text", "Windows", "Layout", "List", "Screen reader", "Animation", "Paths", "Snapping", "Docking", "Templates"};
  for (std::size_t i = 1; i < pages.size(); ++i) {
    galleryPage(static_cast<int>(i), pages[i]);
    EXPECT_FALSE(draws()) << pages[i];
  }
  galleryPage(14, "Code");
  EXPECT_FALSE(draws()) << "Code";
  focusWidgetTabs();
  for (const std::string name : {"Progress", "Lists", "Tree", "Table"}) {
    press(Key::Right);
    expectReport("tab " + name + "$");
    EXPECT_FALSE(draws()) << name;
  }
}

TEST_F(SandboxTest, MarkersArriveByTransitionAndSpring) {
  galleryPage(8, "Animation");
  press(Key::Tab);
  press(Key::Enter);
  expectReport("animation move right");
  expectReport("animation transition arrived");
  next = 0;  // in either order
  expectReport("animation spring arrived", 10.0F);
}

TEST_F(SandboxTest, ThePanelOfTheAnimationPageGrowsAndShrinks) {
  galleryPage(8, "Animation");
  frames(2);
  const auto height = [&] { return at("AnimationPanel", {0.0F, 1.0F}).y - at("AnimationPanel", {0.0F, -1.0F}).y; };
  const float closed = height();
  click("AnimationPanel");
  expectReport("animation panel open$");
  frames(6);
  const float growing = height();
  frames(40);
  const float open = height();
  EXPECT_GT(growing, closed + 2.0F);
  EXPECT_LT(growing, open - 2.0F);
  EXPECT_LE(at("AnimationPanel", {1.0F, 1.0F}).y + 20.0F, at("GalleryTabs", {1.0F, 1.0F}).y);  // the page has room for it
  click("AnimationPanel");
  expectReport("animation panel closed$");
  frames(40);
  EXPECT_NEAR(height(), closed, 0.01F);
}

TEST_F(SandboxTest, AClickedTagGoesFirstAndTheOthersMakeRoom) {
  galleryPage(5, "Layout");
  const glm::vec2 first = at("Tag-red", {-1.0F, 0.0F});
  const glm::vec2 blue = at("Tag-blue", {-1.0F, 0.0F});
  ASSERT_GT(blue.x, first.x + 20.0F);
  click(at("Tag-blue"));
  expectReport("tag blue$");
  frame();
  const float leaving = at("Tag-blue", {-1.0F, 0.0F}).x;
  EXPECT_GT(leaving, first.x + 5.0F);  // on its way
  EXPECT_LT(leaving, blue.x);
  frames(30);
  EXPECT_NEAR(at("Tag-blue", {-1.0F, 0.0F}).x, first.x, 0.01F);
  EXPECT_GT(at("Tag-red", {-1.0F, 0.0F}).x, first.x + 20.0F);
  click(at("Tag-blue"));  // the first one stays the first
  expectReport("tag blue$");
  frames(30);
  EXPECT_NEAR(at("Tag-blue", {-1.0F, 0.0F}).x, first.x, 0.01F);
}

TEST_F(SandboxTest, AListBoundToAStateAddsSortsAndRemovesByKey) {
  galleryPage(6, "List");
  press(Key::Tab, {}, 2);  // To-do or 10000 rows, the field
  type(U"Eggs");
  frame();
  bool follows = false;  // the line below the field, bound to what is typed
  world.each([&](const TextVisual& text) { follows = follows || text.text == "Enter adds \"Eggs\""; });
  EXPECT_TRUE(follows);
  press(Key::Enter);
  expectReport("list added Eggs");
  press(Key::Tab, {}, 2);  // Add, Sort
  press(Key::Enter);
  expectReport("list sorted");
  press(Key::Tab);
  press(Key::Space);
  expectReport("list Apples done");
  press(Key::Tab);
  press(Key::Enter);
  expectReport("list removed Apples");
  press(Key::Enter);  // the focus is on the next row's button
  expectReport("list removed Bread");
}

TEST_F(SandboxTest, AListOf10000RowsIsSelectedInByPointerAndKeyboard) {
  galleryPage(6, "List");
  click(at("ListChoice", {-1.0F, 0.0F}) + glm::vec2{80, 0});
  expectReport("list page 10000 rows");
  frames(2);
  click(at("LongList", {0.0F, -1.0F}) + glm::vec2{0, 12});
  expectReport("long list 1 selected, at 1$");
  press(Key::Down, {.shift = true}, 2);
  expectReport("long list 3 selected, at 3$");
  press(Key::End);
  expectReport("long list 1 selected, at 10000$");
  press(Key::Enter);
  expectReport("long list opened 10000$");
  click("LongListJump");
  expectReport("long list to 5000");
  frames(60);  // it scrolls there smoothly
  click("LongList");
  expectReport("long list 1 selected, at (499\\d|500\\d)$");
  type(U"72");  // items are found by their numbers
  expectReport("long list 1 selected, at 72\\d*$");
  click(at("LongListModes", {-1.0F, 0.0F}) + glm::vec2{8, 0});
  expectReport("long list selection mode 0");
}

TEST_F(SandboxTest, RowsOrColumnsOfALogFitTheirTexts) {
  galleryPage(6, "List");
  press(Key::Tab);
  press(Key::Right, {}, 2);
  expectReport("list page log");
  frames(2);
  const auto row = [this](float y) { return at("LogTable", {-1.0F, -1.0F}) + glm::vec2{20, y}; };
  click(row(35));
  expectReport("log entry 1, [2-9]\\d high");
  press(Key::Down);
  expectReport("log entry 2, \\d+ high");
  click("LogJump");
  expectReport("log to 5000");
  frames(60);
  click(row(60));
  expectReport("log entry (499\\d|500\\d), \\d+ high");
  click(at("LogFits", {-1.0F, 0.0F}) + glm::vec2{100, 0});
  expectReport("log columns fit");
  frames(3);
  press(Key::Tab, {}, 2);
  click(row(35));
  expectReport("log entry \\d+, (22|36) high");
}

TEST_F(SandboxTest, ATableOf10000RowsIsSortedResizedAndSelectedIn) {
  focusWidgetTabs();
  press(Key::Right, {}, 4);
  expectReport("tab Table");
  frames(2);
  const glm::vec2 title = at("PhotoTable", {-1.0F, -1.0F}) + glm::vec2{20, 10};
  click(title);
  expectReport("table sorted by 0 rising");
  click(title);
  expectReport("table sorted by 0 falling");
  press(Key::Right);
  press(Key::Right, {.shift = true});
  expectReport("table column 1 78 wide");
  press(Key::Enter);
  expectReport("table sorted by 1 rising");
  press(Key::Left, {.alt = true});
  expectReport("table column 1 moved from 1 to 0");
  press(Key::Right, {.alt = true});
  expectReport("table column 1 moved from 0 to 1");
  click(title + glm::vec2{0, 50});
  expectReport("table 1 selected, at IMG \\d+$");
  press(Key::Down, {.shift = true}, 2);
  expectReport("table 3 selected, at IMG \\d+$");
  press(Key::F2);
  frames(1);
  type(U"Harbour");
  press(Key::Tab);
  expectReport("table column 0 edited: Harbour, \\d+ KB$");
  frames(1);
  type(U"many");
  press(Key::Enter);  // refused
  frames(1);
  press(Key::Escape);
  frames(1);
  press(Key::Right);
  press(Key::Enter);
  expectReport("table opened Harbour$");
  press(Key::End);
  expectReport("table cursor on column 3 of Harbour$");
  press(Key::Enter);  // to the checkbox in the cell
  frames(1);
  press(Key::Space);
  expectReport("table Harbour (not )?kept$");
  press(Key::Escape);
  frames(1);
  press(Key::Up);
  expectReport("table cursor on column 3 of IMG \\d+$");
}

TEST_F(SandboxTest, ATemplateChangeReachesEveryCardMadeFromIt) {
  galleryPage(12, "Templates");
  press(Key::Tab);
  press(Key::Enter);
  expectReport("templates color \\S+, 3 of 3 cards follow");
  press(Key::Tab);
  press(Key::Enter);
  expectReport("templates badge on, 3 of 3 cards follow");
  expectReport("templates variant follows the badge, keeps its color");
  press(Key::Tab, {}, 3);  // past Add and Revert
  press(Key::Enter);
  expectReport("templates applied Own, on 3 of 3 cards");
  press(Key::Enter);
  expectReport("templates nothing to apply");
  press(Key::Tab);
  press(Key::Enter);
  expectReport("templates printed \\d+ lines, 0 things lost");
}

TEST_F(SandboxTest, AVariantHasAPartElsewhereThanItsBase) {
  galleryPage(12, "Templates");
  press(Key::Tab, {}, 9);  // past Ornate
  press(Key::Enter);
  expectReport("templates variant has the title as in the card, 0 moved");
  press(Key::Enter);
  expectReport("templates variant has the title in its lines, 1 moved");
}

TEST_F(SandboxTest, ATemplateGroupBuildsTheCardsAnotherWay) {
  galleryPage(12, "Templates");
  press(Key::Tab, {}, 8);  // past Save
  press(Key::Enter);
  expectReport("templates group on, 3 ornate cards, titles Card,Own,Card");
  press(Key::Enter);
  expectReport("templates group off, 0 ornate cards, titles Card,Own,Card");
  plum::useTheme(world, "Parchment");
  frames(2);
  press(Key::Enter);
  expectReport("templates group on, 3 ornate cards, titles Card,Own,Card");
  EXPECT_TRUE(plum::templateGroupProblems(world).empty());
  for (const flecs::entity templ : plum::templatesOf(world)) {
    EXPECT_FALSE(plum::dev::hasUnsavedChanges(templ)) << templ.name() << ": shown is not changed";
  }
}

#if PLUM_DEV_TOOLS
// The sandbox on a copy of the assets, to be changed. First, so it goes after the sandbox.
struct AssetsCopy {
  AssetsCopy() {
    folder = std::filesystem::path{::testing::TempDir()} /
             ("plum_sandbox_assets_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::copy(plum::testing_support::testAssets(), folder, std::filesystem::copy_options::recursive);
  }
  ~AssetsCopy() { std::filesystem::remove_all(folder); }
  AssetsCopy(const AssetsCopy&) = delete;
  AssetsCopy& operator=(const AssetsCopy&) = delete;
  std::filesystem::path folder;
};
class SandboxAssetsTest : private AssetsCopy, public SandboxTest {
 protected:
  SandboxAssetsTest() { config.root = folder; }
  // The files are looked at by a thread: real time passes.
  void waitForReport(const std::string& pattern) {
    const std::regex wanted{pattern};
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    const auto there = [&] {
      return std::ranges::any_of(reports, [&](const std::string& line) { return std::regex_match(line, wanted); });
    };
    while (!there() && std::chrono::steady_clock::now() < end) {
      frame();
      std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    EXPECT_TRUE(there()) << pattern;
  }
  [[nodiscard]] const std::filesystem::path& assets() const { return folder; }
};

TEST_F(SandboxAssetsTest, ASavedImageIsLoadedAgain) {
  std::filesystem::copy_file(assets() / "images" / "pixels-4x2.png", assets() / "images" / "density.png",
                             std::filesystem::copy_options::overwrite_existing);
  waitForReport("asset images/density\\.png loaded again");
  std::ofstream{assets() / "images" / "density.png"} << "half";
  waitForReport("asset images/density\\.png keeps what was loaded: .+");
}
#endif

TEST_F(SandboxTest, TheMirrorWindowSharesTheSettingsStates) {
  click("MirrorButton");
  expectReport("mirror opened");
  frames(3);
  click("MirrorSound");
  expectReport("sound off \\(mirror\\)");
  click("MirrorClose");
  expectReport("mirror closed \\(button\\)");
}

TEST_F(SandboxTest, TheMirrorSentOffTheScreenComesBack) {
  testing_support::FakeWindowSystem system{1.0F};
  system.setDisplays({{.name = "Screen", .size = {1500, 1000}, .workPosition = {0, 25}, .workSize = {1500, 975}, .primary = true}});
  sandbox::windowSystem = &system;
  ui->setWindowSystem(&system, &window);
  click("MirrorButton");
  expectReport("mirror opened");
  frames(3);
  testing_support::FakeWindow& mirror = *system.made.at(0);
  mirror.pointerState = {.position = at("MirrorAway"), .primaryDown = true, .inside = true};
  frame();
  mirror.pointerState.primaryDown = false;
  frame();
  expectReport("mirror sent away");
  expectReport("mirror back on screen at \\d+, \\d+");
  EXPECT_EQ(mirror.movedOntoScreen, 1);
  EXPECT_LE(mirror.place.x + mirror.logicalSize().x, 1500.0F);
  sandbox::windowSystem = nullptr;
  scene.reset();  // before the window system goes
  ui.reset();
}

TEST_F(SandboxTest, ArrowKeysMoveTheFocusOverTheKeysWindowsButtons) {
  click("KeysOpen");
  frames(2);
  click("KeysPad5");
  expectReport("^pad 5$");
  press(Key::Right);  // not yet
  press(Key::Enter);
  EXPECT_FALSE(reported("^pad 6$"));
  click("KeysArrows");
  expectReport("arrow keys move the focus");
  click("KeysPad5");
  press(Key::Right);
  press(Key::Enter);
  expectReport("^pad 6$");
  press(Key::Up);
  press(Key::Enter);
  expectReport("^pad 3$");
  press(Key::Left);
  press(Key::Left);
  press(Key::Down);
  press(Key::Enter);
  expectReport("^pad 4$");
}

TEST_F(SandboxTest, TheKeysWindowsSlidersGoByTheKeysAlongThem) {
  click("KeysOpen");
  frames(2);
  click("KeysPad9");
  press(Key::Tab);
  press(Key::Right);
  expectReport("keys slider 6$");
  press(Key::End);
  expectReport("keys slider 10$");
  press(Key::Tab);
  press(Key::Up);
  expectReport("keys upright slider 6$");
  press(Key::PageDown);
  expectReport("keys upright slider 4$");
  click("KeysArrows");
  click(at("KeysUpright", {0.6F, 0.0F}));  // near its upper end
  expectReport("keys upright slider 8$");
  press(Key::Down);
  expectReport("keys upright slider 7$");
  press(Key::Left);  // across it, the focus moves on
  press(Key::Left);
  expectReport("keys slider 9$");
}

TEST_F(SandboxTest, ALibrarysRatingIsClickedAndGoesByKeys) {
  click(at("Rating", {0.8F, 0.0F}));  // the last star
  expectReport("^rating 5$");
  press(Key::Left);
  expectReport("^rating 4$");
  press(Key::Home);
  expectReport("^rating 0$");
}

TEST_F(SandboxTest, AGamepadWorksTheKeysWindow) {
  const auto button = [this](GamepadButton pressed) {
    window.updateGamepads(std::vector{Gamepad{.buttons = Gamepad::bit(pressed)}});
    frame();
    window.updateGamepads(std::vector{Gamepad{}});
    frame();
  };
  click("KeysOpen");
  frames(2);
  window.updateGamepads(std::vector{Gamepad{}});
  frame();
  expectReport("gamepad 1: connected");
  click("KeysPad5");
  button(GamepadButton::Left);
  expectReport("gamepad 1: D-pad left");
  button(GamepadButton::A);
  expectReport("^pad 4$");
  window.updateGamepads(std::vector{Gamepad{.leftStick = {0, 1}}});
  frames(2);
  window.updateGamepads(std::vector{Gamepad{}});
  button(GamepadButton::A);
  expectReport("^pad 7$");
  click("KeysGamepad");
  expectReport("gamepads are the program's");
  click("KeysPad5");
  expectReport("^pad 5$");
  button(GamepadButton::Left);
  expectReport("gamepad 1: D-pad left");
  button(GamepadButton::A);
  EXPECT_TRUE(reports.back().ends_with("gamepad 1: A")) << reports.back();  // no button of the page
}

TEST_F(SandboxTest, TheKeysWindowTellsAKeyFromItsPlace) {
  click("KeysOpen");
  expectReport("keys window opened");
  window.events = {KeyEvent{.key = Key::Z, .place = Key::Y}};  // a German keyboard's Z
  expectReport("key Z at the place of Y");
  frames(2);  // the window is laid out
  click("KeysClose");
  expectReport("keys window closed");
  press(Key::Z);
  EXPECT_FALSE(reported("key Z at the place of Z"));
}

TEST_F(SandboxTest, AMiddleClickClosesAClosableTab) {
  const glm::vec2 tab = at("GalleryTabs", {-1.0F, -1.0F}) + glm::vec2{25, 12};
  move(tab);
  window.pointerState.middleEvents = {{true, tab, {}}, {false, tab, {}}};
  frame();
  expectReport("gallery closed Scrolling");
}

TEST_F(SandboxTest, MaterialsFollowTheirSliderAndAClickAndMoveOnlyWhileShown) {
  std::vector<MaterialBox> drawn;
  ON_CALL(renderer, addMaterial(_)).WillByDefault([](const MaterialShader&) { return MaterialHandle{1}; });
  ON_CALL(renderer, drawMaterial(_)).WillByDefault([&](const MaterialBox& box) { drawn.push_back(box); });
  frame();
  EXPECT_TRUE(drawn.empty());
  galleryPage(13, "Materials");
  frames(3);
  drawn.clear();
  frame();
  EXPECT_EQ(drawn.size(), 3U);
  EXPECT_LE(at("MaterialRipple", {1.0F, 1.0F}).y, at("GalleryTabs", {1.0F, 1.0F}).y);
  EXPECT_LE(at("MaterialRipple", {1.0F, 1.0F}).x, at("GalleryTabs", {1.0F, 1.0F}).x);
  EXPECT_LE(at("GalleryTabs", {1.0F, 1.0F}).y, 720.0F);

  const glm::vec2 level = at("MaterialLevel");
  drag(level, at("MaterialLevel", {0.9F, 0.0F}));
  const std::smatch full = expectReport("material wave (\\d+)% full$");
  EXPECT_GT(std::stoi(full[1]), 50);
  click(at("MaterialRipple", {0.5F, -0.5F}));
  expectReport("material ripple from 0\\.75 0\\.25$");
}

TEST_F(SandboxTest, ClosedGalleryPagesAreRememberedUntilTheyAreReopened) {
  const glm::vec2 tab = at("GalleryTabs", {-1.0F, -1.0F}) + glm::vec2{25, 12};
  move(tab);
  window.pointerState.middleEvents = {{true, tab, {}}, {false, tab, {}}};
  frame();
  expectReport("gallery closed Scrolling");
  frames(2);
  EXPECT_EQ(settings.get<std::vector<std::string>>("gallery/tabs/closed"), (std::vector<std::string>{"Scrolling"}));
  // The window's context menu, its first item.
  move(at("GalleryTabs", {-1.0F, -1.0F}) + glm::vec2{25, -10});
  window.pointerState.secondaryPresses.push_back(window.pointerState.position);
  frames(3);
  press(Key::Down);
  press(Key::Enter);
  expectReport("gallery reopened closed pages");
  frames(3);
  EXPECT_FALSE(settings.value("gallery/tabs/closed"));
}

TEST_F(SandboxTest, ThePanelMovesAsFarAsItsHeaderIsDragged) {
  const glm::vec2 before = at("panelHeader");
  drag(before, before - glm::vec2{300, 150});
  const glm::vec2 moved = at("panelHeader") - before;
  EXPECT_NEAR(moved.x, -300.0F, 1.0F);
  EXPECT_NEAR(moved.y, -150.0F, 1.0F);
  press(Key::F5);
  frames(2);
  EXPECT_NEAR(at("panelHeader").x, before.x, 1.0F) << "F5 puts it back";
}

TEST_F(SandboxTest, TheMenuBarDoesWhatItSays) {
  // The first item of the first menu, with the pointer: the titles are a row from the left.
  const glm::vec2 bar = at("MenuBar", {-1.0F, 0.0F});
  click(bar + glm::vec2{20.0F, 0.0F});
  frames(2);
  press(Key::Down);
  press(Key::Enter);
  expectReport("menu files");
  expectReport("files window opened");
  // Shortcuts, and check marks that follow whatever changed the state.
  const auto item = [this](const char* id) {
    MenuItem found;
    world.each([&](MenuBar& menus) { found = *findMenuItem(menus.menus, id); });
    return found;
  };
  frames(2);
  EXPECT_TRUE(item("motion").checked);
  EXPECT_FALSE(item("in window").enabled);  // it is there already
  press(Key::M, {.shift = true, .control = true});
  expectReport("menu motion");
  expectReport("demo motion off");
  frames(2);
  EXPECT_FALSE(item("motion").checked);
  // The keyboard: F10, to Help, its item.
  press(Key::F10);
  frames(2);
  press(Key::Left);
  frames(2);
  press(Key::Enter);
  frames(2);
  press(Key::Enter);
  expectReport("menu about");
  frames(3);
  click(at("AboutClose"));
  frames(2);
  EXPECT_FALSE(window.shouldClose());
  press(Key::Q, kControl);
  expectReport("menu quit");
  frame();
  EXPECT_TRUE(window.shouldClose());
}

TEST_F(SandboxTest, MenusWithoutRoomAreInTheLastOne) {
  press(Key::F10);
  frames(2);
  press(Key::Right, {}, 2);  // View
  frames(2);
  press(Key::Enter);
  frames(2);
  press(Key::End);
  press(Key::Enter);
  expectReport("menu narrow bar");
  frames(3);
  const auto shown = [this] {
    int count = 0;
    world.each([&](const MenuBar& bar, const MenuBarState& state) { count = bar.menus.size() == 5 && bar.menus[0].label == "Song" ? state.shown : count; });
    return count;
  };
  const int before = shown();
  EXPECT_GT(before, 0);
  EXPECT_LT(before, 5);
  const auto grip = [this] { return at("NarrowMenu", {1.0F, 1.0F}) - glm::vec2{5.0F, 5.0F}; };
  drag(grip(), grip() + glm::vec2{220, 0}, 8);
  frames(2);
  EXPECT_EQ(shown(), 5);
  drag(grip(), grip() - glm::vec2{220, 0}, 8);
  frames(2);
  EXPECT_EQ(shown(), before);
  click(at("NarrowMenuBar", {-1.0F, 0.0F}) + glm::vec2{20, 0});
  frames(2);
  press(Key::Left);  // wraps to the last one
  frames(2);
  press(Key::End);  // Output
  press(Key::Right);
  frames(2);
  press(Key::Enter);
  expectReport("narrow menu Speakers, menu 5 item 1");
  click("NarrowMenuClose");
}

TEST_F(SandboxTest, OnAMacTheSameMenusAreInTheSystemsBar) {
  FakeSystemMenu system;
  ui->setSystemMenu(&system);
  frames(2);
  ASSERT_EQ(system.menus.size(), 5U);
  // View > Menu Bar in the Window, and back from there.
  const int view = 2;
  const int inWindow = 6;
  ASSERT_EQ(system.menus[view].submenu[inWindow].id, "in window");
  system.choices = {{view, inWindow}};
  frame();
  expectReport("menu in window");
  frames(2);
  EXPECT_TRUE(system.menus.empty());
  world.each([](flecs::entity bar, const MenuBar&) { EXPECT_FALSE(bar.has<Hidden>()); });
  ui->setSystemMenu(nullptr);
}

#if PLUM_DEV_TOOLS
TEST_F(SandboxTest, TheInspectorSelectsUndoesAndCloses) {
  inspect(at("panelHeader"));
  const std::string first = reports[next - 1];
  frames(30);  // no double click
  click("panelHeader");
  expectReport("inspector selected .*#\\d+");
  EXPECT_NE(reports[next - 1], first) << "the second click selects the parent";
  const glm::vec2 before = at("panelHeader");
  const glm::vec2 inside = inspectorAt("Move") + glm::vec2{0, 30};
  drag(inside, inside - glm::vec2{60, 0});
  expectReport("inspector can undo Move Column");
  frames(3);
  EXPECT_NEAR(at("panelHeader").x, before.x - 60.0F, 1.0F);
  click(inspectorAt("Undo"));
  frames(3);
  EXPECT_NEAR(at("panelHeader").x, before.x, 1.0F);
  click(inspectorAt("Back"));
  expectReport("inspector selected .*#\\d+");
  EXPECT_EQ(reports[next - 1], first) << "back to what was selected before the parent";
  click(inspectorAt("Pin"));
  expectReport("inspector pinned render view");
  frames(3);
  click(inspectorAt("Unpin"));
  expectReport("inspector unpinned");
  press(Key::F12);
  expectReport("dev mode off");
}

// Failed now and then in the browser test, where the end of the drag got lost.
TEST_F(SandboxTest, AnImageDraggedFromTheInspectorsAssetsOntoTheRenderViewIsAdded) {
  inspect(at("panelHeader"));
  frames(30);
  click("panelHeader");  // the panel itself: it holds children
  expectReport("inspector selected .*#\\d+");
  click(inspectorAt("AssetsTab"));
  click(inspectorAt("Asset"));
  expectReport("inspector asset fonts$");
  press(Key::Down);
  expectReport("inspector asset images$");
  press(Key::Right);
  frames(5);
  type(U"p");
  expectReport("inspector asset images/pixels-4x2\\.png$");
  frames(3);
  drag(inspectorAt("AssetImage"), inspectorAt("ViewMove") + glm::vec2{0, 20}, 8);
  expectReport("inspector can undo Add Image");
}
#endif

}  // namespace
