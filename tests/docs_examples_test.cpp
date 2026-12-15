// The recipes from docs/GUIDE.md, compiled and run, so the guide stays true to the API.
// When this file has to change, update the guide in the same commit.

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "engine/assets/font_cache.hpp"
#include "engine/assets/image_cache.hpp"
#include "engine/ecs/animation.hpp"
#include "engine/ecs/components.hpp"
#include "engine/ecs/focus.hpp"
#include "engine/ecs/interaction.hpp"
#include "engine/ecs/theme.hpp"
#include "engine/ecs/widgets.hpp"
#include "engine/ecs/layout.hpp"
#include "engine/ecs/scene.hpp"
#include "engine/ecs/scroll.hpp"
#include "engine/ecs/text_field.hpp"
#include "mocks.hpp"

namespace {

using ::testing::_;
using ::testing::NiceMock;

fruit::Component<engine::IFontCache, engine::IImageCache> getAssets(engine::IRenderer* renderer,
                                                                   engine::AssetConfig* config) {
  return fruit::createComponent()
      .bindInstance(*renderer)
      .bindInstance(*config)
      .install(engine::getFontCacheComponent)
      .install(engine::getImageCacheComponent);
}

class DocsExamplesTest : public ::testing::Test {
 protected:
  void SetUp() override {
    // The mock renderer keeps the fonts it is given, like the real one.
    ON_CALL(renderer, addFont(_)).WillByDefault([this](std::shared_ptr<engine::SlugFont> f) {
      fonts.push_back(std::move(f));
      return static_cast<engine::FontId>(fonts.size() - 1);
    });
    ON_CALL(renderer, font(_)).WillByDefault([this](engine::FontId id) {
      return id < fonts.size() ? fonts[id] : nullptr;
    });
    ON_CALL(renderer, addImage(_)).WillByDefault([](const engine::ImageData&) { return 1U; });
    assets.emplace(getAssets, rendererInterface, &config);
    font = assets->get<engine::IFontCache*>()->load("fonts/Inter-Regular.ttf");

    // "Setting up an application"
    engine::registerSceneComponents(world);
    engine::registerImageAssets(world, *assets->get<engine::IImageCache*>());
    // Text without its own font uses the default font.
    engine::registerFontAssets(world, *assets->get<engine::IFontCache*>(), "fonts/Inter-Regular.ttf");
    engine::registerInteractionComponents(world);
    engine::registerLayoutComponents(world);
    engine::registerFocusComponents(world);
    engine::registerTextFieldComponents(world, nullptr);
    engine::registerScrollComponents(world);
    engine::registerWidgetComponents(world);
    engine::registerAnimationComponents(world);
    root = world.entity("scene").set<engine::Transform2D>({});
  }

  // "The frame loop", with a scripted pointer and keyboard.
  void frame(flecs::entity layoutRoot, std::vector<engine::InputEvent> events = {},
             engine::PointerState pointerState = {}) {
    scrolling.update(root, pointerState, focus.focused(), events, seconds);
    engine::updateLayout(layoutRoot, glm::vec2{0.0F}, renderer);
    engine::updateWidgets(world, renderer);
    engine::updateWorldTransforms(root);
    pointer.update(root, pointerState);
    focus.update(root, events, &pointer);
    engine::updateTextFields(world, pointer, pointerState, seconds, renderer);
    engine::submitDrawables(root, renderer);
    seconds += 0.016F;
  }

  NiceMock<engine::testing_support::MockRenderer> renderer;
  engine::IRenderer* rendererInterface = &renderer;
  engine::AssetConfig config{ENGINE_TEST_ASSETS_DIR};
  std::vector<std::shared_ptr<engine::SlugFont>> fonts;
  std::optional<fruit::Injector<engine::IFontCache, engine::IImageCache>> assets;
  engine::FontHandle font;
  flecs::world world;
  flecs::entity root;
  engine::PointerInteraction pointer;
  engine::FocusManager focus;
  engine::ScrollInteraction scrolling;
  float seconds{0.0F};
};

engine::KeyEvent press(engine::Key key) { return {key, engine::KeyAction::Press, {}}; }

TEST_F(DocsExamplesTest, RecipesWorkAsDescribed) {
  // "A laid-out panel"
  const flecs::entity panel =
      world.entity()
          .child_of(root)
          .set<engine::Transform2D>({.position = {40, 40}})  // the panel itself is placed by hand
          .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Column,
                                         .padding = {12, 12, 12, 12}, .gap = 8,
                                         .align = engine::LayoutAlign::Stretch})
          .set<engine::LayoutItem>({engine::SizeRule::fixed(300), engine::SizeRule::fit()})
          .set<engine::BoxVisual>({.color = {0.11F, 0.12F, 0.16F, 1.0F}});
  const flecs::entity row = world.entity().child_of(panel).set<engine::Transform2D>({})
      .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Row})
      .set<engine::LayoutItem>({});
  world.entity().child_of(row).set<engine::Transform2D>({}).set<engine::LayoutItem>({})
      .set<engine::TextVisual>({.text = "Volume"});
  world.entity().child_of(row).set<engine::Transform2D>({})
      .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fixed(1)});
  const flecs::entity value = world.entity().child_of(row).set<engine::Transform2D>({})
      .set<engine::LayoutItem>({}).set<engine::TextVisual>({.text = "80 %"});

  // "A button"
  const flecs::entity parent = panel;
  const flecs::entity button =
      world.entity()
          .child_of(parent)
          .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Row,
                                         .padding = {14, 6, 14, 6}})
          .set<engine::BoxVisual>({.color = {0.36F, 0.42F, 0.95F, 1.0F}, .cornerRadii = glm::vec4{6}})
          .add<engine::Interactive>()
          .add<engine::Focusable>();
  world.entity().child_of(button).set<engine::TextVisual>({.text = "OK", .size = 16.0F});
  int clicks = 0;
  button.observe<engine::Click>([&](engine::Click&) { ++clicks; });
  const flecs::entity cancel = engine::makeButton(parent, "Cancel", {.textSize = 16.0F});
  int cancels = 0;
  cancel.observe<engine::Click>([&](engine::Click&) { ++cancels; });

  // "A text field"
  const flecs::entity name =
      world.entity()
          .child_of(panel)
          .set<engine::Transform2D>({})
          .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fit()})
          .set<engine::BoxVisual>({.color = {0.07F, 0.08F, 0.1F, 1.0F}})
          .set<engine::TextField>({.size = 15.0F, .placeholder = "your name"});
  std::string submitted;
  name.observe<engine::TextSubmitted>([&submitted, name] {
    submitted = name.get<engine::TextField>().text();
  });

  // "A scrolling list"
  const flecs::entity list =
      world.entity()
          .child_of(panel)
          .set<engine::Transform2D>({})
          .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Column,
                                         .gap = 2, .align = engine::LayoutAlign::Stretch})
          .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fixed(120)})
          .set<engine::ScrollContainer>({});
  for (int i = 0; i < 50; ++i) {
    world.entity().child_of(list).set<engine::Transform2D>({}).set<engine::LayoutItem>({})
        .set<engine::TextVisual>({.text = "Row " + std::to_string(i)});
  }

  // "Fonts in the scene"
  world.entity().child_of(parent).set<engine::Transform2D>({}).set<engine::TextVisual>({.text = "Hi"});
  const flecs::entity big = world.entity().child_of(parent).set<engine::Transform2D>({})
      .set<engine::TextVisual>({.fontPath = "fonts/Inter-Regular.otf", .text = "Hi", .size = 24});
  EXPECT_TRUE(big.get<engine::TextVisual>().font);
  EXPECT_NE(big.get<engine::TextVisual>().font, value.get<engine::TextVisual>().font);

  // "An image by path"
  const flecs::entity icon = world.entity().child_of(root).set<engine::Transform2D>({.position = {100, 100}})
      .set<engine::ImageVisual>({.path = "images/icon-128.png", .size = {32, 32}});

  frame(panel);
  // The value sits at the right end of its row (inside the 12 px padding).
  const float valueRight = value.get<engine::Transform2D>().position.x + value.get<engine::LayoutRect>().size.x;
  EXPECT_NEAR(valueRight, 300.0F - 24.0F, 1.0F);
  EXPECT_TRUE(icon.get<engine::ImageVisual>().image);

  // Tab focuses the button (first focusable), Enter clicks it.
  frame(panel, {press(engine::Key::Tab), press(engine::Key::Enter)});
  EXPECT_EQ(clicks, 1);
  // The next Tab reaches the makeButton one, which clicks the same way.
  frame(panel, {press(engine::Key::Tab), press(engine::Key::Enter)});
  EXPECT_EQ(cancels, 1);
  EXPECT_EQ(cancel.get<engine::Button>().label.get<engine::TextVisual>().text, "Cancel");
  // Tab to the text field, type, submit.
  frame(panel, {press(engine::Key::Tab), engine::TextEvent{U'A'}, engine::TextEvent{U'l'},
                press(engine::Key::Enter)});
  EXPECT_EQ(submitted, "Al");

  // The wheel over the list scrolls it.
  const glm::mat3 listWorld = list.get<engine::WorldTransform2D>().matrix;
  const glm::vec2 overList{listWorld * glm::vec3{20.0F, 20.0F, 1.0F}};
  frame(panel, {}, {.position = overList, .inside = true, .wheel = {0.0F, -1.0F}});
  EXPECT_GT(list.get<engine::ScrollContainer>().offset.y, 0.0F);

  // "Dragging: a movable panel and a slider"
  const flecs::entity header = row;
  const flecs::entity track = world.entity().child_of(panel).set<engine::Transform2D>({})
      .set<engine::LayoutItem>({engine::SizeRule::fixed(200), engine::SizeRule::fixed(6)});
  header.set<engine::Draggable>({.target = panel});
  const flecs::entity knob =
      world.entity()
          .child_of(track)
          .set<engine::Transform2D>({.position = {0, 3}})
          .set<engine::BoxVisual>({.size = {14, 14}})
          .set<engine::Draggable>({.vertical = false, .min = {0, 3}, .max = {200, 3}, .threshold = 0});
  float volume = 0.0F;
  knob.observe<engine::DragMove>([&volume](engine::DragMove& move) {
    volume = move.position.x / 200.0F;  // 0..1
  });
  frame(panel);

  auto drag = [&](flecs::entity what, glm::vec2 by) {
    const glm::vec2 from{what.get<engine::WorldTransform2D>().matrix * glm::vec3{4.0F, 2.0F, 1.0F}};
    frame(panel, {}, {.position = from, .primaryDown = true, .inside = true});
    frame(panel, {}, {.position = from + by, .primaryDown = true, .inside = true});
    frame(panel, {}, {.position = from + by, .primaryDown = false, .inside = true});
  };
  drag(header, {50, 30});
  EXPECT_EQ(panel.get<engine::Transform2D>().position, glm::vec2(90, 70));
  drag(knob, {80, 40});
  EXPECT_FLOAT_EQ(volume, 0.4F);
  EXPECT_EQ(knob.get<engine::Transform2D>().position, glm::vec2(80, 3));
  EXPECT_EQ(clicks, 1);  // drags do not click

  // "Drag and drop: a reorderable list" (rows of the scrolling list)
  std::vector<flecs::entity> listRows;
  list.children([&](flecs::entity e) {
    if (e.has<engine::LayoutItem>()) {
      listRows.push_back(e);
    }
  });
  for (const flecs::entity listRow : listRows) {
    listRow.set<engine::Draggable>({.dropKind = "row"}).set<engine::DropTarget>({.accepts = "row"});
    listRow.observe<engine::Drop>([listRow](engine::Drop& drop) {
      if (drop.local.y < listRow.get<engine::LayoutRect>().size.y * 0.5F) {
        engine::placeBefore(drop.dragged, listRow);
      } else {
        engine::placeAfter(drop.dragged, listRow);
      }
    });
  }
  // Stop the smooth scroll the wheel started above, so the rows hold still.
  list.ensure<engine::ScrollContainer>().offset = {0, 0};
  list.ensure<engine::ScrollContainer>().animating = false;
  frame(panel);
  const flecs::entity first = listRows[0];
  const flecs::entity second = listRows[1];
  const glm::vec2 firstAt{first.get<engine::WorldTransform2D>().matrix * glm::vec3{5.0F, 3.0F, 1.0F}};
  const float rowHeight = first.get<engine::LayoutRect>().size.y;
  const glm::vec2 lowerHalfOfSecond{second.get<engine::WorldTransform2D>().matrix *
                                    glm::vec3{5.0F, rowHeight * 0.75F, 1.0F}};
  frame(panel, {}, {.position = firstAt, .primaryDown = true, .inside = true});
  frame(panel, {}, {.position = lowerHalfOfSecond, .primaryDown = true, .inside = true});
  EXPECT_TRUE(second.has<engine::DropHovered>());
  frame(panel, {}, {.position = lowerHalfOfSecond, .primaryDown = false, .inside = true});
  std::vector<flecs::entity> order;
  list.children([&](flecs::entity e) {
    if (e.has<engine::LayoutItem>()) {
      order.push_back(e);
    }
  });
  EXPECT_EQ(order[0], second);
  EXPECT_EQ(order[1], first);

  // "Widgets: a slider, a resize handle, a reorderable list"
  float lastValue = -1.0F;
  const flecs::entity volumeSlider = world.entity()
      .child_of(panel)
      .set<engine::Transform2D>({})
      .set<engine::LayoutItem>({engine::SizeRule::fixed(160), engine::SizeRule::fixed(6)})
      .set<engine::Slider>({.value = 50, .min = 0, .max = 100, .step = 1});
  volumeSlider.observe<engine::ValueChanged>([&](engine::ValueChanged& changed) { lastValue = changed.value; });
  const flecs::entity handle =
      world.entity().child_of(panel).set<engine::Transform2D>({}).set<engine::ResizeHandle>({});
  const flecs::entity widgetList = world.entity().child_of(panel).set<engine::Transform2D>({})
      .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Column})
      .set<engine::LayoutItem>({});
  for (int i = 0; i < 3; ++i) {
    world.entity().child_of(widgetList).set<engine::Transform2D>({})
        .set<engine::LayoutItem>({engine::SizeRule::fixed(50), engine::SizeRule::fixed(20)})
        .set<engine::BoxVisual>({});
  }
  widgetList.set<engine::ReorderableChildren>({.kind = "row"});
  frame(panel);
  int knobs = 0;
  volumeSlider.children([&](flecs::entity e) { knobs += e.has<engine::SliderKnob>() ? 1 : 0; });
  EXPECT_EQ(knobs, 1);
  EXPECT_EQ(handle.get<engine::Transform2D>().position, panel.get<engine::LayoutRect>().size - 12.0F);
  widgetList.children([&](flecs::entity e) {
    if (e.has<engine::LayoutItem>()) {
      EXPECT_TRUE(e.has<engine::Draggable>());
    }
  });
  // A click on the slider's track at 3/4 sets the value.
  const glm::vec2 onTrack{volumeSlider.get<engine::WorldTransform2D>().matrix * glm::vec3{120.0F, 3.0F, 1.0F}};
  frame(panel, {}, {.position = onTrack, .primaryDown = true, .inside = true});
  frame(panel, {}, {.position = onTrack, .primaryDown = false, .inside = true});
  EXPECT_EQ(lastValue, 75.0F);

  // ... "A color picker (here without alpha)."
  glm::vec4 pickedColor{0.0F};
  const flecs::entity picker = world.entity()
      .child_of(panel)
      .set<engine::Transform2D>({})
      .set<engine::LayoutItem>({})
      .set<engine::ColorPicker>({.color = {0.9F, 0.4F, 0.1F, 1.0F}, .alpha = false});
  picker.observe<engine::ColorChanged>([&](engine::ColorChanged& c) { pickedColor = c.color; });
  frame(panel);
  frame(panel);
  EXPECT_EQ(picker.get<engine::ColorPicker>().hex.get<engine::TextField>().text(), "#E6661A");
  picker.get<engine::ColorPicker>().hex.ensure<engine::TextField>().editor.setText("#00FF00");
  picker.get<engine::ColorPicker>().hex.emit<engine::TextChanged>();
  EXPECT_EQ(pickedColor, glm::vec4(0, 1, 0, 1));

  // ... "A dropdown selection."
  int pickedQuality = -1;
  const flecs::entity quality = world.entity()
      .child_of(panel)
      .set<engine::Transform2D>({})
      .set<engine::LayoutItem>({engine::SizeRule::fixed(120), engine::SizeRule::fit()})
      .set<engine::Dropdown>({.options = {"Low", "Medium", "High"}, .selected = 1});
  quality.observe<engine::SelectionChanged>([&](engine::SelectionChanged& s) { pickedQuality = s.index; });
  frame(panel);
  focus.focus(quality);
  frame(panel, {press(engine::Key::Enter)});  // opens
  frame(panel, {press(engine::Key::Down), press(engine::Key::Enter)});  // Medium -> High
  EXPECT_EQ(pickedQuality, 2);
  EXPECT_FALSE(quality.get<engine::Dropdown>().open);

  // "Theming"
  const flecs::entity title = world.entity().child_of(panel).set<engine::Transform2D>({})
      .set<engine::LayoutItem>({}).set<engine::TextVisual>({.text = "Title"});
  panel.set<engine::Themed>({.box = engine::ThemeColor::Window, .border = engine::ThemeColor::Border});
  title.set<engine::Themed>({.text = engine::ThemeColor::Text});
  world.set<engine::Theme>(engine::Theme::light());
  engine::Theme brand = engine::Theme::dark();
  brand.set(engine::ThemeColor::Accent, {0.9F, 0.4F, 0.1F, 1.0F});
  world.set<engine::Theme>(brand);
  std::vector<engine::Box> drawnBoxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const engine::Box& b) { drawnBoxes.push_back(b); });
  frame(panel);
  ASSERT_FALSE(drawnBoxes.empty());
  EXPECT_EQ(drawnBoxes.front().color, brand[engine::ThemeColor::Window]);  // the panel, drawn first
}

TEST_F(DocsExamplesTest, AWindowWithALiveLabel) {
  // "A window with a live label"
  const flecs::entity window = engine::makeWindow(
      root, {.position = {600, 40}, .width = engine::SizeRule::fixed(220), .layer = 2, .title = "Status"});
  engine::makeLabel(window, "Everything is fine");
  // The label's update lives with it: updateAnimations() runs it every frame.
  const flecs::entity uptime = engine::makeLabel(window, "", 0.0F, engine::ThemeColor::TextDim);
  uptime.set<engine::Animated>({[](flecs::entity e, const engine::AnimationTime& time) {
    e.ensure<engine::TextVisual>().text = "up " + std::to_string(static_cast<int>(time.seconds)) + " s";
  }});
  const flecs::entity close = engine::makeButton(window, "Close");
  close.observe<engine::Click>([window](engine::Click&) { window.add<engine::Hidden>(); });

  engine::updateAnimations(world, 3.5F);
  frame(window);
  EXPECT_EQ(uptime.get<engine::TextVisual>().text, "up 3 s");
  EXPECT_EQ(window.get<engine::LayoutRect>().size.x, 220.0F);
  // Clicking Close hides the window.
  const glm::vec2 at{close.get<engine::WorldTransform2D>().matrix *
                     glm::vec3{close.get<engine::LayoutRect>().size * 0.5F, 1.0F}};
  frame(window, {}, {.position = at, .primaryDown = true, .inside = true});
  frame(window, {}, {.position = at, .inside = true});
  EXPECT_TRUE(window.has<engine::Hidden>());
}

}  // namespace
