// SPDX-License-Identifier: MPL-2.0
// UI drawn into textures (ui_texture.hpp), without a GPU: a UiTexture entity gets a surface, is
// laid out at its size and drawn into it, is shown by ImageVisuals, and takes the input the
// program sends, also from where it is shown turned and scaled.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <map>
#include <optional>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "plum/core/ids.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/ui_texture.hpp"
#include "plum/render/affine2d.hpp"
#include "ids.hpp"
#include "mocks.hpp"

namespace {

using namespace plum;
using ::testing::_;
using ::testing::NiceMock;

class UiTextureTest : public ::testing::Test {
 protected:
  struct Begun {
    FramebufferSize size;
    float scale{};
  };

  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{800, 600}));
    ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(2.0F));
    ON_CALL(renderer, addTextureSurface(_)).WillByDefault([this](FramebufferSize) {
      testing_support::next(lastSurface);
      return TextureSurface{.surface = lastSurface, .image = static_cast<ImageId>(100 + indexOf(lastSurface))};
    });
    ON_CALL(renderer, currentSurface()).WillByDefault([this] { return current; });
    ON_CALL(renderer, beginSurface(_, _, _)).WillByDefault([this](SurfaceId id, FramebufferSize size, float scale) {
      current = id;
      begun[id] = {size, scale};
    });
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const Box&) { ++boxes[current]; });
    ON_CALL(renderer, drawImage(_)).WillByDefault([this](const Image& image) { images.push_back(image); });
    // A texture whose whole area is a panel with a button at (20, 10), 60 x 30.
    screen = world.entity();
    compose(screen, UiTexture{.size = {200, 100}, .contentScale = 1.5F}, LayoutContainer{.padding = {20, 10, 0, 0}});
    button = spawn(screen, BoxVisual{}, LayoutItem{SizeRule::fixed(60), SizeRule::fixed(30)}, Interactive{});
    button.observe<Click>([this](Click& click) { clicks.push_back(click.position); });
  }

  // A frame in which the program passes the pointer on to the texture.
  void frame(const PointerState& pointer = {}, std::vector<InputEvent> textureEvents = {}) {
    if (shown.id() != 0) {
      ui.sendInput(screen, ui.pointerOn(shown, pointer), textureEvents);
    }
    ui.update(root, {.pointer = pointer}, renderer);
  }
  void draw() {
    boxes.clear();
    images.clear();
    ui.draw(root, renderer);
  }
  static PointerState at(glm::vec2 position, bool down = false) {
    return {.position = position, .primaryDown = down, .inside = true};
  }

  NiceMock<testing_support::MockRenderer> renderer;
  flecs::world world;
  UiSystem ui{world};
  flecs::entity root = world.entity("scene").set<Transform2D>({});
  flecs::entity screen;
  flecs::entity button;
  flecs::entity shown;
  std::vector<glm::vec2> clicks;
  SurfaceId lastSurface{0};
  SurfaceId current{kMainSurface};
  std::map<SurfaceId, Begun> begun;
  std::map<SurfaceId, int> boxes;
  std::vector<Image> images;
};

TEST_F(UiTextureTest, IsLaidOutDrawnAndShown) {
  shown = spawn(root, ShowsUiTexture{screen});
  frame();
  ASSERT_TRUE(ui.textureSurface(screen));
  EXPECT_EQ(screen.get<LayoutRect>().size, glm::vec2(200, 100));
  EXPECT_EQ(viewportOf(button), glm::vec2(200, 100));
  draw();
  const SurfaceId surface = ui.textureSurface(screen)->surface;
  EXPECT_EQ(boxes[surface], 1);
  EXPECT_EQ(boxes[kMainSurface], 0);
  EXPECT_EQ(begun[surface].size, (FramebufferSize{300, 150}));
  EXPECT_EQ(begun[surface].scale, 1.5F);
  // The main window is current again, as large as it was.
  EXPECT_EQ(current, kMainSurface);
  EXPECT_EQ(begun[kMainSurface].size, (FramebufferSize{1600, 1200}));
  ASSERT_EQ(images.size(), 1U);
  EXPECT_EQ(images[0].image, ui.textureSurface(screen)->image);
  EXPECT_EQ(images[0].size, glm::vec2(200, 100));  // logical pixels
}

TEST_F(UiTextureTest, IsMadeAnewForAnotherSizeAndFreedWithItsEntity) {
  shown = spawn(root, ShowsUiTexture{screen});
  frame();
  const TextureSurface made = *ui.textureSurface(screen);
  EXPECT_CALL(renderer, addTextureSurface(_)).Times(0);
  screen.set<UiTexture>({.size = {120, 80}});
  frame();
  draw();
  EXPECT_EQ(begun[made.surface].size, (FramebufferSize{120, 80}));
  EXPECT_EQ(screen.get<LayoutRect>().size, glm::vec2(120, 80));
  EXPECT_EQ(shown.get<ImageVisual>().image.size(), glm::uvec2(120, 80));

  EXPECT_CALL(renderer, removeSurface(made.surface));
  EXPECT_CALL(renderer, removeImage(_)).Times(0);
  screen.destruct();
  frame();
  draw();
  EXPECT_FALSE(shown.get<ImageVisual>().image);
  EXPECT_TRUE(images.empty());  // not another image that has the id 0
}

TEST_F(UiTextureTest, ATextureThatCannotBeMadeIsLeftOut) {
  ON_CALL(renderer, addTextureSurface(_)).WillByDefault([](FramebufferSize) -> TextureSurface {
    throw std::invalid_argument("too large");
  });
  shown = spawn(root, ShowsUiTexture{screen});
  frame();
  frame();
  draw();
  EXPECT_FALSE(ui.textureSurface(screen));
  EXPECT_TRUE(images.empty());
}

TEST_F(UiTextureTest, TakesOnlyTheInputSentToIt) {
  frame();
  ui.update(root, {.pointer = at({40, 20}, true)}, renderer);
  ui.update(root, {.pointer = at({40, 20}, false)}, renderer);
  EXPECT_TRUE(clicks.empty());
  // Positions of the program's own, a ray into its world for example.
  ui.sendInput(screen, at({40, 20}, true));
  ui.update(root, {}, renderer);
  EXPECT_TRUE(button.has<Pressed>());
  ui.sendInput(screen, at({41, 20}));
  ui.update(root, {}, renderer);
  EXPECT_EQ(clicks, (std::vector<glm::vec2>{{41, 20}}));
  EXPECT_TRUE(button.has<Hovered>());
  ui.update(root, {}, renderer);  // nothing sent: the pointer is gone
  EXPECT_FALSE(button.has<Hovered>());
}

TEST_F(UiTextureTest, HasAFocusOfItsOwn) {
  button.add<Focusable>();
  const flecs::entity other = spawn(root, BoxVisual{.size = {10, 10}}, Interactive{}, Focusable{});
  frame();
  const std::vector<InputEvent> tab{KeyEvent{.key = Key::Tab}};
  ui.sendInput(screen, {}, tab);
  ui.update(root, {}, renderer);
  ASSERT_NE(ui.focus(screen), nullptr);
  EXPECT_EQ(ui.focus(screen)->focused(), button);
  EXPECT_FALSE(other.has<Focused>());
}

// Shown turned by a quarter, twice as large, off the origin, and only its left half.
TEST_F(UiTextureTest, ThePointerIsFoundWhereTheTextureIsShownTurnedAndScaled) {
  shown = spawn(root,
                Transform2D{.position = {400, 300}, .rotation = glm::half_pi<float>(), .scale = {2, 2}},
                ImageVisual{.size = {100, 100}, .uv = {0, 0, 0.5F, 1}},
                ShowsUiTexture{screen}, Interactive{});
  frame();
  // On the texture (40, 20): in the image, whose origin is its middle, (-10, -30).
  const glm::vec2 onButton = transformPoint(affine2D({400, 300}, glm::half_pi<float>(), {2, 2}), {-10, -30});
  EXPECT_NEAR(onButton.x, 460.0F, 1e-3F);
  EXPECT_NEAR(onButton.y, 280.0F, 1e-3F);
  const std::optional<glm::vec2> point = pointOnTexture(shown, onButton);
  ASSERT_TRUE(point);
  EXPECT_NEAR(point->x, 40.0F, 1e-3F);
  EXPECT_NEAR(point->y, 20.0F, 1e-3F);

  frame(at(onButton));
  EXPECT_TRUE(button.has<Hovered>());
  frame(at(onButton, true));
  frame(at(onButton));
  ASSERT_EQ(clicks.size(), 1U);
  EXPECT_NEAR(clicks[0].x, 40.0F, 1e-3F);
  EXPECT_NEAR(clicks[0].y, 20.0F, 1e-3F);
  // Where an upright picture would have the button there is none.
  frame(at({380, 240}, true));
  frame(at({380, 240}));
  EXPECT_EQ(clicks.size(), 1U);
}

TEST_F(UiTextureTest, AShownTextureGetsThePressesMadeOnItOnly) {
  shown = spawn(root, Transform2D{.position = {100, 50}}, ShowsUiTexture{screen}, Interactive{});
  std::vector<glm::vec2> moves;
  button.add<TracksPointer>();
  button.observe<PointerHeld>([&](PointerHeld& held) { moves.push_back(held.position); });
  frame();
  const glm::vec2 onButton{40, 20};  // the image's middle is at (100, 50), so no offset
  // Pressed beside it and dragged onto it: no press there.
  frame(at({500, 500}, true));
  frame(at(onButton, true));
  EXPECT_FALSE(button.has<Pressed>());
  frame(at(onButton));
  EXPECT_TRUE(clicks.empty());
  // Pressed on it and dragged away: it follows, up to the release out there.
  frame(at(onButton, true));
  frame(at({500, 500}, true));
  frame(at({501, 500}));
  ASSERT_EQ(moves.size(), 3U);
  EXPECT_LT(glm::distance(moves[0], onButton), 0.01F);
  EXPECT_LT(glm::distance(moves[1], {500, 500}), 0.01F);
  EXPECT_LT(glm::distance(moves[2], {501, 500}), 0.01F);
  EXPECT_FALSE(button.has<Pressed>());
  EXPECT_TRUE(clicks.empty());
  // A click shorter than a frame.
  PointerState quick = at(onButton);
  quick.buttonEvents = {{true, onButton, {}}, {false, onButton, {}}};
  frame(quick);
  EXPECT_EQ(clicks.size(), 1U);
  // Something in front of it takes the pointer.
  spawn(root, Transform2D{.position = onButton}, DrawOrder{.z = 1}, BoxVisual{.size = {30, 30}}, Interactive{});
  frame();
  frame(at(onButton, true));
  frame(at(onButton));
  EXPECT_EQ(clicks.size(), 1U);
}

TEST_F(UiTextureTest, TheWheelScrollsInsideTheTexture) {
  const flecs::entity list = spawn(screen, LayoutContainer{}, LayoutItem{SizeRule::fixed(80), SizeRule::fixed(40)},
                                   ScrollContainer{.vertical = true, .smooth = false}, Interactive{});
  spawn(list, BoxVisual{}, LayoutItem{SizeRule::fixed(60), SizeRule::fixed(400)});
  shown = spawn(root, Transform2D{.position = {100, 50}}, ShowsUiTexture{screen}, Interactive{}, TakesWheel{});
  frame();
  const glm::vec2 middle = transformPoint(list.get<WorldTransform2D>().matrix, {20, 20});
  frame(at(middle));
  PointerState wheel = at(middle);
  wheel.wheel = {0, -1};
  frame(wheel);
  EXPECT_GT(list.get<ScrollState>().offset.y, 0.0F);
}

TEST_F(UiTextureTest, TwoFingersReachACanvasInTheTexture) {
  const flecs::entity canvas = spawn(screen, LayoutItem{SizeRule::fixed(80), SizeRule::fixed(40)}, BoxVisual{}, Interactive{}, TakesWheel{});
  shown = spawn(root, Transform2D{.position = {100, 50}}, ShowsUiTexture{screen}, Interactive{}, TakesWheel{});
  float zoomed = 0.0F;
  canvas.observe<WheelTurned>([&zoomed](WheelTurned& wheel) { zoomed += wheel.modifiers.control ? wheel.steps.y : 0.0F; });
  frame();
  const auto two = [&](float apart) {
    PointerState fingers = at(transformPoint(canvas.get<WorldTransform2D>().matrix, {40.0F - apart, 20}), true);
    fingers.touch = true;
    fingers.secondFinger = transformPoint(canvas.get<WorldTransform2D>().matrix, {40.0F + apart, 20});
    frame(fingers);
  };
  two(10);
  two(20);
  two(30);
  EXPECT_GT(zoomed, 0.5F);
}

// The texture on a mesh of the program's: a quarter turn, twice as large, around (300, 300).
TEST_F(UiTextureTest, TheProgramSaysWhereAMeshShowsIt) {
  frame();
  bool covered = false;
  const auto find = [&](glm::vec2 point) -> std::optional<glm::vec2> {
    const glm::vec2 from = (point - glm::vec2{300, 300}) * 0.5F;
    const glm::vec2 on = glm::vec2{from.y, -from.x} + glm::vec2{100, 50};
    const bool reached = on.x >= 0 && on.y >= 0 && on.x <= 200 && on.y <= 100 && !covered;
    return reached ? std::optional{on} : std::nullopt;
  };
  const auto step = [&](const PointerState& pointer) {
    ui.sendInput(screen, ui.pointerOnMesh(screen, pointer, find));
    ui.update(root, {.pointer = pointer}, renderer);
  };
  // The button's middle, (50, 25) in the texture.
  const glm::vec2 onButton{350, 200};
  ASSERT_EQ(find(onButton), glm::vec2(50, 25));
  step(at(onButton));
  EXPECT_TRUE(button.has<Hovered>());
  step(at(onButton, true));
  EXPECT_TRUE(button.has<Pressed>());
  step(at(onButton));
  EXPECT_EQ(clicks, (std::vector<glm::vec2>{{50, 25}}));
  // Released off the mesh: the last place on it.
  step(at(onButton, true));
  step(at({10, 10}, true));
  EXPECT_TRUE(button.has<Pressed>());
  step(at({10, 10}));
  EXPECT_FALSE(button.has<Pressed>());
  // Pressed beside it and dragged onto it: none of its presses.
  clicks.clear();
  step(at({10, 10}, true));
  step(at(onButton, true));
  EXPECT_FALSE(button.has<Pressed>());
  step(at(onButton));
  // Something in front of it.
  covered = true;
  step(at(onButton, true));
  step(at(onButton));
  EXPECT_TRUE(clicks.empty());
}

}  // namespace
