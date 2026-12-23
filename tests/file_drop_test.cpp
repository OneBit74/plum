// SPDX-License-Identifier: MPL-2.0
// Files dropped on the window (PointerState::fileDrops) reach the FileDropTarget they are for.
#include <gtest/gtest.h>

#include <filesystem>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "plum/core/file.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/widgets.hpp"
#include "fake_windows.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;
using namespace plum::testing_support;
using Paths = std::vector<std::filesystem::path>;

class FileDropTest : public UiFixture {
 protected:
  // A target of 100 x 50 whose top-left is at `position`.
  flecs::entity area(glm::vec2 position, std::vector<std::string> extensions = {}, float rotation = 0.0F) {
    const flecs::entity made = spawn(root, Transform2D{.position = position, .rotation = rotation},
                                     BoxVisual{.size = {100, 50}, .pivot = {0, 0}},
                                     FileDropTarget{.extensions = std::move(extensions)});
    listen(made);
    return made;
  }
  void listen(flecs::entity target) {
    target.observe<FilesDropped>([this](flecs::entity self, FilesDropped& dropped) {
      ++drops;
      droppedOn = self;
      last = dropped;
    });
  }
  // What gets `paths` dropped at `at`; an invalid entity: nothing.
  flecs::entity drop(glm::vec2 at, Paths paths = {"/tmp/a.png"}) {
    droppedOn = {};
    last = {};
    PointerState pointer{.position = {1, 1}};  // elsewhere: where the drop was is what counts
    pointer.fileDrops.push_back({.paths = std::move(paths), .position = at});
    frame(std::move(pointer));
    return droppedOn;
  }

  int drops{0};
  flecs::entity droppedOn;
  FilesDropped last;
};

TEST_F(FileDropTest, TheTargetUnderTheDropGetsTheFilesOnce) {
  const flecs::entity left = area({100, 100});
  const flecs::entity right = area({300, 100});
  EXPECT_EQ(drop({310, 120}, {"/tmp/a.png", "/tmp/a folder"}), right);
  EXPECT_EQ(last.paths, (Paths{"/tmp/a.png", "/tmp/a folder"}));
  EXPECT_TRUE(last.others.empty());
  EXPECT_EQ(last.position, glm::vec2(310, 120));
  EXPECT_EQ(last.local, glm::vec2(10, 20));
  frame();
  EXPECT_EQ(drops, 1);
  EXPECT_EQ(drop({110, 120}), left);
  EXPECT_FALSE(drop({250, 120}).is_valid());
}

TEST_F(FileDropTest, ATurnedTargetIsHitWhereItIsDrawn) {
  // Turned by 45 degrees around its top-left corner at (200, 200).
  const flecs::entity turned = area({200, 200}, {}, std::numbers::pi_v<float> / 4.0F);
  const float half = std::numbers::sqrt2_v<float> / 2.0F;
  EXPECT_EQ(drop(glm::vec2{200, 200} + (90.0F * glm::vec2{half, half})), turned);
  EXPECT_NEAR(last.local.x, 90.0F, 1e-3F);
  EXPECT_NEAR(last.local.y, 0.0F, 1e-3F);
  // Inside its upright bounding box, not on it.
  EXPECT_FALSE(drop({260, 210}).is_valid());
  EXPECT_FALSE(drop({175, 280}).is_valid());
}

TEST_F(FileDropTest, ExtensionsDecideWhatATargetTakes) {
  const flecs::entity outer = area({100, 100});
  const flecs::entity images = spawn(outer, Transform2D{}, BoxVisual{.size = {40, 40}, .pivot = {0, 0}},
                                     FileDropTarget{.extensions = {"png", ".JPG", "tar.gz"}});
  listen(images);
  EXPECT_EQ(drop({110, 110}, {"/x/a.PNG", "/x/b.txt", "/x/c.jpg", "/x/d.tar.gz"}), images);
  EXPECT_EQ(last.paths, (Paths{"/x/a.PNG", "/x/c.jpg", "/x/d.tar.gz"}));
  EXPECT_EQ(last.others, (Paths{"/x/b.txt"}));
  // Nothing for it: the one around it takes them.
  for (const char* name : {"/x/b.txt", "/x/png", "/x/.png", "/x/apng", "/x/a.png.txt"}) {
    EXPECT_EQ(drop({110, 110}, {name}), outer) << name;
  }
}

TEST_F(FileDropTest, NamesInAnyScriptArriveAsTheyAre) {
  area({100, 100}, {"png"});
  const std::filesystem::path name = pathFromText("/tmp/Gr\u00FC\u00DFe \u65E5\u672C\u8A9E \U0001F351.png");
  EXPECT_TRUE(drop({110, 110}, {name}).is_valid());
  EXPECT_EQ(last.paths, Paths{name});
  EXPECT_EQ(pathText(last.paths.front()), "/tmp/Gr\u00FC\u00DFe \u65E5\u672C\u8A9E \U0001F351.png");
}

TEST_F(FileDropTest, ControlsOnATargetDoNotGetInTheWay) {
  const flecs::entity target = area({100, 100});
  spawn(target, Transform2D{}, BoxVisual{.size = {40, 40}, .pivot = {0, 0}}, Interactive{});
  EXPECT_EQ(drop({110, 110}), target);
}

TEST_F(FileDropTest, AWindowCoversWhatIsBehindItAndTheRootTakesTheRest) {
  area({100, 100});
  const flecs::entity window = makeWindow(root, {.position = {90, 90}, .width = SizeRule::fixed(200)});
  spawn(window, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(100)});
  frame();
  EXPECT_FALSE(drop({110, 110}).is_valid());
  root.set<FileDropTarget>({});
  listen(root);
  EXPECT_EQ(drop({110, 110}), root);  // around the window
  EXPECT_EQ(drop({700, 500}), root);  // over nothing
  window.set<FileDropTarget>({.extensions = {"txt"}});
  listen(window);
  EXPECT_EQ(drop({110, 110}, {"/x/a.txt"}), window);
  EXPECT_EQ(drop({110, 110}, {"/x/a.png"}), root);
}

TEST_F(FileDropTest, NothingGoesPastAModal) {
  area({100, 100});
  root.set<FileDropTarget>({});
  listen(root);
  const flecs::entity dialog = makeWindow(root, {.position = {300, 300}, .width = SizeRule::fixed(200)});
  spawn(dialog, LayoutItem{SizeRule::fixed(100), SizeRule::fixed(100)});
  dialog.add<Modal>();
  frame();
  EXPECT_FALSE(drop({110, 110}).is_valid());
  EXPECT_FALSE(drop({310, 310}).is_valid());
  dialog.set<FileDropTarget>({});
  listen(dialog);
  EXPECT_EQ(drop({310, 310}), dialog);
  EXPECT_FALSE(drop({110, 110}).is_valid());
}

TEST_F(FileDropTest, ADropIsAUserActionAndItsHandlerMayDeleteTheTarget) {
  const flecs::entity target = area({100, 100});
  int actions = 0;
  root.observe<UserAction>([&actions] { ++actions; });
  const flecs::entity other = area({300, 100});
  other.observe<FilesDropped>([](flecs::entity self, FilesDropped&) { self.destruct(); });
  EXPECT_EQ(drop({110, 110}), target);
  EXPECT_EQ(actions, 1);
  drop({310, 110});
  EXPECT_FALSE(other.is_alive());
  EXPECT_FALSE(drop({310, 110}).is_valid());
}

TEST_F(FileDropTest, ANativeWindowGetsItsOwnDropsAndAModalOneKeepsTheOthersFromTheirs) {
  FakeWindow main{WindowConfig{}, 1.0F};
  FakeWindowSystem windows{1.0F};
  ui.setWindowSystem(&windows, &main);
  const flecs::entity behind = area({10, 10});
  const flecs::entity tool = makeNativeWindow(world, {.title = "Tool", .size = {240, 120}});
  tool.set<FileDropTarget>({});
  listen(tool);
  frame();
  FakeWindow& toolWindow = *windows.made.at(0);
  toolWindow.pointerState.fileDrops.push_back({.paths = {"/x/a.png"}, .position = {20, 20}});
  frame();
  EXPECT_EQ(droppedOn, tool);
  toolWindow.pointerState.fileDrops.clear();
  EXPECT_EQ(drop({20, 20}), behind);
  tool.add<Modal>();
  frame();
  EXPECT_FALSE(drop({20, 20}).is_valid());
}

}  // namespace
