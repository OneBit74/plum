// SPDX-License-Identifier: MPL-2.0
// The recipes from docs/GUIDE.md, compiled and run, so the guide stays true to the API.
// When this file has to change, update the guide in the same commit.

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "plum/core/ids.hpp"
#include "plum/assets/font_cache.hpp"
#include "plum/assets/image_cache.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/list_view.hpp"
#include "plum/ecs/selection.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/behaviors.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/table_view.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "fake_file_dialogs.hpp"
#include "guide_examples.hpp"
#include "mocks.hpp"

namespace {

using ::testing::_;
using ::testing::NiceMock;

fruit::Component<plum::IFontCache, plum::IImageCache> getAssets(plum::IRenderer* renderer,
                                                                   plum::AssetConfig* config) {
  return fruit::createComponent()
      .bindInstance(*renderer)
      .bindInstance(*config)
      .install(plum::getFontCacheComponent)
      .install(plum::getImageCacheComponent);
}

class DocsExamplesTest : public ::testing::Test {
 protected:
  void SetUp() override {
    // The mock renderer keeps the fonts it is given, like the real one.
    ON_CALL(renderer, addFont(_)).WillByDefault([this](std::shared_ptr<plum::SlugFont> f) {
      fonts.push_back(std::move(f));
      return static_cast<plum::FontId>(fonts.size() - 1);
    });
    ON_CALL(renderer, font(_)).WillByDefault([this](plum::FontId id) {
      return plum::indexOf(id) < fonts.size() ? fonts[plum::indexOf(id)] : nullptr;
    });
    ON_CALL(renderer, addImage(_)).WillByDefault([](const plum::ImageData&) { return plum::ImageId{1}; });
    assets.emplace(getAssets, rendererInterface, &config);
    font = assets->get<plum::IFontCache*>()->load("fonts/Inter-Regular.ttf");

    // "Setting up an application"
    ui.emplace(world);
    plum::registerImageAssets(world, *assets->get<plum::IImageCache*>());
    // Text without its own font uses the default font.
    plum::registerFontAssets(world, *assets->get<plum::IFontCache*>(), "fonts/Inter-Regular.ttf");
    root = world.entity("scene").set<plum::Transform2D>({});
  }

  // "The frame loop", with a scripted pointer and keyboard.
  // (Animations run in step(), with a time the tests choose.)
  void frame(std::vector<plum::InputEvent> events = {}, plum::PointerState pointerState = {}) {
    ui->update(root, {.pointer = std::move(pointerState), .events = events, .seconds = seconds}, renderer);
    ui->draw(root, renderer);
    seconds += 0.016F;
  }

  NiceMock<plum::testing_support::MockRenderer> renderer;
  plum::IRenderer* rendererInterface = &renderer;
  plum::AssetConfig config{PLUM_TEST_ASSETS_DIR};
  std::vector<std::shared_ptr<plum::SlugFont>> fonts;
  std::optional<fruit::Injector<plum::IFontCache, plum::IImageCache>> assets;
  plum::FontHandle font;
  flecs::world world;
  std::optional<plum::UiSystem> ui;
  flecs::entity root;
  float seconds{0.0F};
};

plum::KeyEvent press(plum::Key key) { return {key, plum::KeyAction::Press, {}}; }

// The recipes of docs/GUIDE.md are examples in docs/examples/guide_examples.cpp (the guide
// shows their code next to a picture rendered from it). Each test builds one and checks
// that it behaves as the guide says. Entities are found by what they are.
class RecipeTest : public DocsExamplesTest {
 protected:
  flecs::entity build(const std::string& name) {
    layoutRoot = plum::guide::example(name).build(root);
    frame();
    frame();  // widgets set their parts up and lay them out from the next frame
    return layoutRoot;
  }
  void step(std::vector<plum::InputEvent> events = {}, plum::PointerState pointer = {}) {
    frame(std::move(events), std::move(pointer));
  }
  // The entities under `parent` (depth first) for which `test` holds.
  template <typename Test>
  std::vector<flecs::entity> all(flecs::entity parent, Test test) {
    std::vector<flecs::entity> found;
    parent.children([&](flecs::entity child) {
      if (test(child)) {
        found.push_back(child);
      }
      for (const flecs::entity e : all(child, test)) {
        found.push_back(e);
      }
    });
    return found;
  }
  template <typename Test>
  flecs::entity first(Test test) {
    const std::vector<flecs::entity> found = all(root, test);
    return found.empty() ? flecs::entity{} : found.front();
  }
  static glm::vec2 at(flecs::entity e, glm::vec2 local) {
    return glm::vec2{e.get<plum::WorldTransform2D>().matrix * glm::vec3{local, 1.0F}};
  }
  static glm::vec2 center(flecs::entity e) { return at(e, e.get<plum::LayoutRect>().size * 0.5F); }
  void click(glm::vec2 point) {
    step({}, {.position = point, .primaryDown = true, .inside = true});
    step({}, {.position = point, .inside = true});
  }
  void drag(glm::vec2 from, glm::vec2 to) {
    step({}, {.position = from, .primaryDown = true, .inside = true});
    step({}, {.position = to, .primaryDown = true, .inside = true});
    step({}, {.position = to, .inside = true});
  }
  static std::string text(flecs::entity e) { return e.get<plum::TextVisual>().text; }

  flecs::entity layoutRoot;
};

TEST_F(RecipeTest, MaterialsShareAShaderAndFollowTheirParameters) {
  std::vector<plum::MaterialBox> drawn;
  ON_CALL(renderer, addMaterial(_)).WillByDefault([](const plum::MaterialShader&) { return plum::MaterialHandle{4}; });
  ON_CALL(renderer, drawMaterial(_)).WillByDefault([&](const plum::MaterialBox& box) { drawn.push_back(box); });
  plum::registerMaterials(world, renderer, plum::guide::shaders());
  build("recipe-materials");
  drawn.clear();
  step();
  ASSERT_EQ(drawn.size(), 2U);
  EXPECT_EQ(drawn[0].material.id, 4U);
  EXPECT_EQ(drawn[1].material.id, 4U);
  EXPECT_GT(drawn[1].time, 0.0F);
  const flecs::entity button = first([](flecs::entity e) { return e.has<plum::Button>(); });
  for (const float charge : {0.8F, 0.9F, 1.0F, 1.0F}) {
    click(center(button));
    drawn.clear();
    step();
    EXPECT_NEAR(drawn.at(1).parameters[0].x, charge, 1e-5F);
  }
  EXPECT_EQ(drawn[0].parameters[0].x, 0.3F);
}

TEST_F(RecipeTest, AButtonClicksByMouseAndKeyboard) {
  build("recipe-button");
  const flecs::entity byHand = first([](flecs::entity e) { return e.has<plum::Focusable>() && !e.has<plum::Button>(); });
  const flecs::entity cancel = first([](flecs::entity e) { return e.has<plum::Button>(); });
  int clicks = 0;
  int cancels = 0;
  byHand.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  cancel.observe<plum::Click>([&](plum::Click&) { ++cancels; });
  // Tab focuses the hand-built button (the first focusable), Enter clicks it; the next Tab
  // reaches the makeButton one.
  step({press(plum::Key::Tab), press(plum::Key::Enter)});
  EXPECT_EQ(clicks, 1);
  step({press(plum::Key::Tab), press(plum::Key::Enter)});
  EXPECT_EQ(cancels, 1);
  click(center(byHand));
  EXPECT_EQ(clicks, 2);
  EXPECT_EQ(text(cancel.get<plum::Button>().label), "Cancel");
}

TEST_F(RecipeTest, ThemingRestylesThePanel) {
  std::vector<plum::Box> drawn;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& b) { drawn.push_back(b); });
  build("recipe-theming");
  const plum::Theme& theme = plum::themeOf(world);
  EXPECT_EQ(theme[plum::ThemeColor::Accent], glm::vec4(0.9F, 0.4F, 0.1F, 1.0F));
  drawn.clear();
  step();
  ASSERT_FALSE(drawn.empty());
  EXPECT_EQ(drawn.front().color, theme[plum::ThemeColor::Window]);  // the panel, drawn first
  EXPECT_EQ(drawn.front().borderColor, theme[plum::ThemeColor::Border]);
}

TEST_F(RecipeTest, ALaidOutPanelPushesTheValueRight) {
  const flecs::entity panel = build("recipe-panel");
  EXPECT_EQ(panel.get<plum::LayoutRect>().size.x, 300.0F);
  const flecs::entity value = first([](flecs::entity e) { return e.has<plum::TextVisual>() && text(e) == "80 %"; });
  // The value ends at the right of its row, inside the 12 px padding.
  const float right = value.get<plum::Transform2D>().position.x + value.get<plum::LayoutRect>().size.x;
  EXPECT_NEAR(right, 300.0F - 24.0F, 1.0F);
}

TEST_F(RecipeTest, SpawnComposesACardFromComponentsAndBundles) {
  const flecs::entity card = build("recipe-spawn");
  EXPECT_EQ(card.get<plum::LayoutRect>().size.x, 220.0F);
  EXPECT_EQ(card.get<plum::Themed>().box, plum::ThemeColor::Raised);
  EXPECT_TRUE(card.has<plum::BoxVisual>());
  // The Caption bundle put both its members: the text and its dim theme role.
  const flecs::entity caption =
      first([](flecs::entity e) { return e.has<plum::TextVisual>() && text(e) == "38 GB of 64 GB used"; });
  ASSERT_TRUE(caption.is_valid());
  EXPECT_EQ(caption.get<plum::TextVisual>().size, 13.0F);
  EXPECT_EQ(caption.get<plum::Themed>().text, plum::ThemeColor::TextDim);
  // The fill is 60 % of its track, which grows to the card's width inside the padding.
  const flecs::entity fill = first([](flecs::entity e) {
    return e.has<plum::Themed>() && e.get<plum::Themed>().box == plum::ThemeColor::Accent && !e.has<plum::Floating>();
  });
  ASSERT_TRUE(fill.is_valid());
  EXPECT_NEAR(fill.get<plum::LayoutRect>().size.x, 0.6F * (220.0F - 24.0F), 1.0F);
  // The dot stays where it was placed: layout leaves Floating entities alone.
  const flecs::entity dot = first([](flecs::entity e) { return e.has<plum::Floating>(); });
  ASSERT_TRUE(dot.is_valid());
  EXPECT_EQ(dot.get<plum::Transform2D>().position, glm::vec2(200, 18));
}

TEST_F(RecipeTest, TemplateInstancesKeepTheirNamesAndFollowTheTemplate) {
  const flecs::entity row = build("recipe-templates");
  const flecs::entity tag = plum::findTemplate(world, "Tag");
  ASSERT_TRUE(tag.is_valid());
  const auto tags = all(row, [&](flecs::entity e) { return plum::templateOf(e) == tag && plum::instanceRoot(e) == e; });
  ASSERT_EQ(tags.size(), 3U);
  EXPECT_EQ(text(plum::part(tags[0], "name")), "family");
  EXPECT_EQ(text(plum::part(tags[2], "name")), "sports");
  for (const flecs::entity t : tags) {
    EXPECT_EQ(plum::part(t, "dot").get<plum::Themed>().box, plum::ThemeColor::Accent) << "the template's change";
  }
  // The names are overrides: a new template name reaches none of them.
  plum::writeField<plum::TextVisual>(plum::part(tag, "name"), "text", "\"New\"");
  step();
  EXPECT_EQ(text(plum::part(tags[1], "name")), "work");
  EXPECT_TRUE(plum::isOverridden<plum::TextVisual>(plum::part(tags[1], "name"), "text"));
}

TEST_F(RecipeTest, AVariantFollowsItsBaseExceptForWhatItChanges) {
  const flecs::entity row = build("recipe-variants");
  const flecs::entity tag = plum::findTemplate(world, "PlainTag");
  const flecs::entity urgent = plum::findTemplate(world, "UrgentTag");
  EXPECT_EQ(plum::baseOf(urgent), tag);
  const auto tags = all(row, [](flecs::entity e) { return plum::instanceRoot(e) == e; });
  ASSERT_EQ(tags.size(), 2U);
  EXPECT_EQ(plum::templateOf(tags[1]), urgent);
  EXPECT_EQ(tags[1].get<plum::Themed>().box, plum::ThemeColor::Danger);
  EXPECT_EQ(tags[1].get<plum::Themed>().radius, plum::ThemeRadius::Round) << "the base's change";
  EXPECT_EQ(text(plum::part(tags[1], "name")), "Urgent");
  EXPECT_EQ(text(plum::part(tags[1], "mark")), "!");
  EXPECT_FALSE(plum::part(tags[0], "mark").is_valid());
}

TEST_F(RecipeTest, AThemeBuildsTheNamePlatesAnotherWay) {
  const flecs::entity row = build("recipe-template-groups");
  const auto plates = all(row, [](flecs::entity e) { return plum::instanceRoot(e) == e; });
  ASSERT_EQ(plates.size(), 2U);
  EXPECT_TRUE(plum::part(plates[0], "ribbon").is_valid());
  EXPECT_EQ(text(plum::part(plates[1], "name")), "Grace");
  plum::useTheme(world, "Light");
  frame();
  EXPECT_FALSE(plum::part(plates[0], "ribbon").is_valid());
  EXPECT_EQ(plum::templateOf(plates[0]), plum::findTemplate(world, "NamePlate"));
  EXPECT_EQ(text(plum::part(plates[1], "name")), "Grace");
}

TEST_F(RecipeTest, EachStepperCountsThroughItsBehavior) {
  const flecs::entity row = build("recipe-behaviors");
  const auto steppers = all(row, [](flecs::entity e) { return plum::instanceRoot(e) == e; });
  ASSERT_EQ(steppers.size(), 2U);
  EXPECT_TRUE(plum::behaviorProblems(root).empty());
  click(center(plum::part(steppers[0], "more")));
  click(center(plum::part(steppers[0], "more")));
  click(center(plum::part(steppers[1], "less")));
  EXPECT_EQ(text(plum::part(steppers[0], "value")), "2");
  EXPECT_EQ(text(plum::part(steppers[1], "value")), "-1");
}

TEST_F(RecipeTest, DraggingMovesThePanelAndTheKnob) {
  const flecs::entity panel = build("recipe-dragging");
  const flecs::entity header = first([](flecs::entity e) { return e.has<plum::Draggable>() && e.has<plum::TextVisual>(); });
  const glm::vec2 start = panel.get<plum::Transform2D>().position;
  drag(at(header, {4, 4}), at(header, {4, 4}) + glm::vec2{50, 30});
  EXPECT_EQ(panel.get<plum::Transform2D>().position, start + glm::vec2(50, 30));
  const flecs::entity knob = first([](flecs::entity e) { return e.has<plum::Draggable>() && e.has<plum::BoxVisual>(); });
  const flecs::entity volume = first([](flecs::entity e) { return e.has<plum::TextVisual>() && text(e).starts_with("Volume"); });
  drag(at(knob, {0, 0}), at(knob, {0, 0}) + glm::vec2{-80, 40});  // only along the track
  EXPECT_EQ(knob.get<plum::Transform2D>().position, glm::vec2(40, 3));
  EXPECT_EQ(text(volume), "Volume 20 %");
}

TEST_F(RecipeTest, DragAndDropReordersTheRows) {
  const flecs::entity list = build("recipe-drag-drop");
  const auto rows = [&] { return all(list, [](flecs::entity e) { return e.has<plum::DropTarget>(); }); };
  ASSERT_EQ(rows().size(), 4U);
  const flecs::entity apples = rows()[0];
  const flecs::entity bread = rows()[1];
  const float height = bread.get<plum::LayoutRect>().size.y;
  step({}, {.position = at(apples, {5, 3}), .primaryDown = true, .inside = true});
  step({}, {.position = at(bread, {5, height * 0.75F}), .primaryDown = true, .inside = true});
  EXPECT_TRUE(bread.has<plum::DropHovered>());
  step({}, {.position = at(bread, {5, height * 0.75F}), .inside = true});
  EXPECT_EQ(rows()[0], bread);  // dropped on the lower half: after it
  EXPECT_EQ(rows()[1], apples);
}

TEST_F(RecipeTest, WidgetsWork) {
  const flecs::entity panel = build("recipe-widgets");
  const flecs::entity slider = first([](flecs::entity e) { return e.has<plum::Slider>(); });
  const flecs::entity dropdown = first([](flecs::entity e) { return e.has<plum::Dropdown>(); });
  const flecs::entity handle = first([](flecs::entity e) { return e.has<plum::ResizeHandle>(); });
  const flecs::entity list = first([](flecs::entity e) { return e.has<plum::ReorderableChildren>(); });
  EXPECT_EQ(all(slider, [](flecs::entity e) { return e.has<plum::SliderKnob>(); }).size(), 1U);
  EXPECT_EQ(handle.get<plum::Transform2D>().position, panel.get<plum::LayoutRect>().size - 12.0F);
  for (const flecs::entity row : all(list, [](flecs::entity e) { return e.has<plum::Button>(); })) {
    EXPECT_TRUE(row.has<plum::Draggable>());
  }
  const flecs::entity status = first([](flecs::entity e) { return e.has<plum::TextVisual>() && text(e) == "Change something"; });
  // A click on the slider's track at 3/4 sets the value.
  click(at(slider, {slider.get<plum::LayoutRect>().size.x * 0.75F, 3.0F}));
  EXPECT_EQ(slider.get<plum::Slider>().value, 75.0F);
  EXPECT_EQ(text(status), "Volume 75");
  // The dropdown opens and chooses with the keyboard.
  ui->focus().focus(dropdown);
  step({press(plum::Key::Enter)});                           // opens
  step({press(plum::Key::Down), press(plum::Key::Enter)});  // Medium -> High
  EXPECT_EQ(text(status), "Quality 2");
  EXPECT_FALSE(dropdown.get<plum::DropdownState>().open);
}

TEST_F(RecipeTest, TheColorPickerShowsAndTakesHex) {
  build("color-picker");
  const flecs::entity picker = first([](flecs::entity e) { return e.has<plum::ColorPicker>(); });
  step();
  const flecs::entity hex = picker.get<plum::ColorPickerState>().hex;
  EXPECT_EQ(hex.get<plum::TextField>().text, plum::colorToHex(picker.get<plum::ColorPicker>().color, true));
  hex.ensure<plum::TextField>().text = "#00FF00";
  hex.emit<plum::TextChanged>();
  // The example makes the picked color the theme's accent.
  EXPECT_EQ(glm::vec3(plum::themeOf(world)[plum::ThemeColor::Accent]), glm::vec3(0, 1, 0));
}

TEST_F(RecipeTest, ATextFieldGreetsOnEnter) {
  build("recipe-text-field");
  const flecs::entity greeting = first([](flecs::entity e) { return e.has<plum::TextVisual>() && !e.has<plum::Button>(); });
  EXPECT_EQ(text(greeting), "What is your name?");
  step({press(plum::Key::Tab), plum::TextEvent{U'A'}, plum::TextEvent{U'l'}, press(plum::Key::Enter)});
  EXPECT_EQ(text(greeting), "Hello, Al!");
}

TEST_F(RecipeTest, CodeIsSelectedButNotChanged) {
  build("recipe-code");
  const flecs::entity code = first([](flecs::entity e) { return e.has<plum::TextField>(); });
  const std::string before = code.get<plum::TextField>().text;
  step({press(plum::Key::Tab), plum::TextEvent{U'x'}, press(plum::Key::Backspace)});
  EXPECT_EQ(code.get<plum::TextField>().text, before);
  step({plum::KeyEvent{.key = plum::Key::End, .action = plum::KeyAction::Press, .modifiers = {.shift = true}}});
  EXPECT_EQ(code.get<plum::TextFieldState>().editor.selectedText(), "int main() {");
}

TEST_F(RecipeTest, TheListScrollsWithTheWheel) {
  build("recipe-scrolling");
  const flecs::entity list = first([](flecs::entity e) { return e.has<plum::ScrollContainer>(); });
  step({}, {.position = at(list, {20, 20}), .inside = true, .wheel = {0.0F, -1.0F}});
  EXPECT_GT(list.get<plum::ScrollState>().offset.y, 0.0F);
}

TEST_F(RecipeTest, TheProgramTakesItsOwnLink) {
  build("recipe-links");
  const flecs::entity status = first([](flecs::entity e) {
    const plum::TextVisual* t = e.try_get<plum::TextVisual>();
    return t != nullptr && t->text == "No link used yet";
  });
  step({press(plum::Key::Tab), press(plum::Key::Enter)});  // the manual: the browser's
  EXPECT_EQ(text(status), "No link used yet");
  step({press(plum::Key::Tab), press(plum::Key::Enter)});
  EXPECT_EQ(text(status), "Ctrl+S saves");
}

TEST_F(RecipeTest, FontsByPathAreLoadedAndShared) {
  build("recipe-fonts");
  const std::vector<flecs::entity> texts = all(root, [](flecs::entity e) {
    const plum::TextVisual* t = e.try_get<plum::TextVisual>();
    return t != nullptr && t->size >= 20.0F;  // not the window's title
  });
  ASSERT_EQ(texts.size(), 2U);
  EXPECT_TRUE(texts[0].get<plum::TextVisual>().font);  // the default font
  EXPECT_TRUE(texts[1].get<plum::TextVisual>().font);
  EXPECT_NE(texts[0].get<plum::TextVisual>().font, texts[1].get<plum::TextVisual>().font);
}

TEST_F(RecipeTest, ImagesLoadByPathAndMissingOnesShowAPlaceholder) {
  build("recipe-images");
  const std::vector<flecs::entity> images = all(root, [](flecs::entity e) { return e.has<plum::ImageVisual>(); });
  ASSERT_EQ(images.size(), 6U);
  EXPECT_TRUE(images[0].get<plum::ImageVisual>().image);
  EXPECT_FALSE(images[0].get<plum::ImageVisual>().image.isMissing());
  EXPECT_TRUE(images[1].get<plum::ImageVisual>().image.isMissing());
  EXPECT_FALSE(images[2].get<plum::ImageVisual>().image.isMissing());
  EXPECT_EQ(images[2].get<plum::LayoutRect>().size, glm::vec2(48, 48));
  EXPECT_FALSE(images[3].get<plum::ImageVisual>().image.isMissing());
  EXPECT_EQ(plum::cornerRadiiOf(images[3]), plum::CornerRadii{24});
  // The frame is as large as its text and padding, with its borders as given.
  EXPECT_FALSE(images[4].get<plum::ImageVisual>().image.isMissing());
  EXPECT_GT(images[4].get<plum::LayoutRect>().size.x, 80.0F);
  EXPECT_EQ(images[4].get<plum::ImageVisual>().slices, glm::vec4(11, 11, 11, 11));
  EXPECT_FALSE(images[5].get<plum::ImageVisual>().image.isMissing());
  EXPECT_EQ(images[5].get<plum::ImageVisual>().repeatX, plum::ImageRepeat::Round);
}

TEST_F(RecipeTest, WireEndsSnapOntoSocketsAndFollowTheirNodes) {
  build("recipe-snapping");
  const std::vector<flecs::entity> sockets = all(root, [](flecs::entity e) { return e.has<plum::SnapPoint>(); });
  const std::vector<flecs::entity> ends = all(root, [](flecs::entity e) {
    return e.has<plum::Draggable>() && e.get<plum::Draggable>().dropKind == "wire";
  });
  const flecs::entity wire = first([](flecs::entity e) { return e.has<plum::PathVisual>(); });
  ASSERT_EQ(sockets.size(), 2U);
  ASSERT_EQ(ends.size(), 2U);
  // The first end sits on the first socket from the first frame.
  EXPECT_EQ(at(ends[0], {0, 0}), at(sockets[0], {0, 0}));
  // Dragged to 6 px beside the second socket, the other end snaps onto it and stays.
  drag(at(ends[1], {0, 0}), at(sockets[1], {0, 0}) + glm::vec2{-4, 4});
  EXPECT_TRUE(ends[1].has<plum::SnappedTo>(sockets[1]));
  EXPECT_EQ(at(ends[1], {0, 0}), at(sockets[1], {0, 0}));
  EXPECT_EQ(ends[1].parent(), ends[0].parent());  // still the canvas's child
  // Dragging the node carries the end, and the wire is redrawn to it.
  const flecs::entity node = sockets[1].parent();
  const glm::vec2 corner = at(node, {30, 30});
  drag(corner, corner + glm::vec2{-20, -40});
  EXPECT_EQ(at(ends[1], {0, 0}), at(sockets[1], {0, 0}));
  const glm::vec2 last = wire.get<plum::PathVisual>().path.subpaths().front().segments.back().end();
  EXPECT_EQ(last, ends[1].get<plum::Transform2D>().position);
}

TEST_F(RecipeTest, PathsDrawSplinesFillsChainsAndRopes) {
  build("recipe-paths");
  const std::vector<flecs::entity> paths = all(root, [](flecs::entity e) { return e.has<plum::PathVisual>(); });
  ASSERT_EQ(paths.size(), 4U);
  const flecs::entity chain = first([](flecs::entity e) { return e.has<plum::ChainVisual>(); });
  EXPECT_TRUE(chain.get<plum::ChainVisual>().image);
  EXPECT_FALSE(chain.get<plum::ChainVisual>().alternate.isMissing());
  const flecs::entity rope = first([](flecs::entity e) { return e.has<plum::PathImageVisual>(); });
  EXPECT_FALSE(rope.get<plum::PathImageVisual>().image.isMissing());

  int strokes = 0;
  int fills = 0;
  int bent = 0;
  int images = 0;
  EXPECT_CALL(renderer, drawPath(_)).WillRepeatedly([&](const plum::PathDraw& draw) {
    strokes += draw.stroke ? 1 : 0;
    fills += draw.fill ? 1 : 0;
  });
  EXPECT_CALL(renderer, drawPathImage(_)).WillRepeatedly([&](const plum::PathImage&) { ++bent; });
  EXPECT_CALL(renderer, drawImage(_)).WillRepeatedly([&](const plum::Image&) { ++images; });
  step();
  EXPECT_EQ(strokes, 2);
  EXPECT_EQ(fills, 1);
  EXPECT_EQ(bent, 1);
  EXPECT_GE(images, 10);  // the chain's links
}

TEST_F(RecipeTest, AWindowWithALiveLabel) {
  const flecs::entity window = build("recipe-live-label");
  seconds = 3.5F;
  step();
  const flecs::entity uptime = first([](flecs::entity e) { return e.has<plum::TextVisual>() && text(e).starts_with("up "); });
  EXPECT_EQ(text(uptime), "up 3 s");
  EXPECT_EQ(window.get<plum::LayoutRect>().size.x, 220.0F);
  // Clicking Close hides the window.
  click(center(first([](flecs::entity e) { return e.has<plum::Button>(); })));
  EXPECT_TRUE(window.has<plum::Hidden>());
}

TEST_F(RecipeTest, AnimatingValuesFollowsWhatTheHandlerSets) {
  build("recipe-animation");
  const flecs::entity more = first([](flecs::entity e) { return e.has<plum::Button>(); });
  const flecs::entity fill = first([](flecs::entity e) {
    return e.has<plum::BoxVisual>() && e.has<plum::Floating>() && e.get<plum::BoxVisual>().size.y == 8.0F;
  });
  const flecs::entity spinner = first([](flecs::entity e) {
    return e.has<plum::BoxVisual>() && e.has<plum::Floating>() && e.get<plum::BoxVisual>().size.y == 10.0F;
  });
  ASSERT_TRUE(fill.is_valid());
  ASSERT_TRUE(spinner.is_valid());
  const float turned = spinner.get<plum::Transform2D>().rotation;
  step();
  EXPECT_GT(spinner.get<plum::Transform2D>().rotation, turned);  // it spins
  // A click: the width is not 100 at once, it springs there.
  click(center(more));
  EXPECT_EQ(fill.get<plum::BoxVisual>().size.x, 50.0F);
  step();
  const float moving = fill.get<plum::BoxVisual>().size.x;
  EXPECT_GT(moving, 50.0F);
  EXPECT_LT(moving, 100.0F);
  // Two clicks more while it moves: each adds to where it is heading, up to full.
  click(center(more));
  click(center(more));
  for (int i = 0; i < 200; ++i) {
    step();
  }
  EXPECT_EQ(fill.get<plum::BoxVisual>().size.x, 200.0F);
  EXPECT_EQ(fill.get<plum::BoxVisual>().color, glm::vec4(0.3F, 0.8F, 0.4F, 1));  // faded to green
  const float stopped = spinner.get<plum::Transform2D>().rotation;
  step();
  EXPECT_EQ(spinner.get<plum::Transform2D>().rotation, stopped);
}

TEST_F(RecipeTest, AClickLetsThePictureSwingToBothSides) {
  build("recipe-keyframes");
  const flecs::entity picture = first([](flecs::entity e) { return e.has<plum::ImageVisual>(); });
  const flecs::entity ring = first([](flecs::entity e) { return e.has<plum::Button>(); });
  click(center(ring));
  float least = 0.0F;
  float most = 0.0F;
  for (int i = 0; i < 100; ++i) {
    step();
    least = std::min(least, picture.get<plum::Transform2D>().rotation);
    most = std::max(most, picture.get<plum::Transform2D>().rotation);
  }
  EXPECT_NEAR(most, 0.5F, 0.05F);
  EXPECT_NEAR(least, -0.4F, 0.05F);
  EXPECT_EQ(picture.get<plum::Transform2D>().rotation, 0.0F);
}

TEST_F(RecipeTest, AMenuBarEditsAndShowsACheckMark) {
  build("recipe-menu-bar");
  step();
  const flecs::entity bar = first([](flecs::entity e) { return e.has<plum::MenuBar>(); });
  const flecs::entity field = first([](flecs::entity e) { return e.has<plum::TextField>(); });
  const flecs::entity count = first([](flecs::entity e) { return e.has<plum::TextVisual>() && text(e) == "Word count: 0"; });
  field.ensure<plum::TextField>().text = "some text";
  const auto shortcut = [this](plum::Shortcut keys) {
    step({plum::keyOf(keys, plum::shortcutStyleOf(world))});
    step();
  };
  shortcut({.key = plum::Key::L, .shift = true});
  EXPECT_TRUE(count.has<plum::Hidden>());
  EXPECT_FALSE(plum::findMenuItem(bar.ensure<plum::MenuBar>().menus, "view.count")->checked);
  shortcut({.key = plum::Key::L, .shift = true});
  EXPECT_FALSE(count.has<plum::Hidden>());
  // File > New with the pointer and the keyboard.
  click(center(bar.get<plum::MenuBarState>().titles.front()));
  step();
  step({press(plum::Key::Down)});
  step({press(plum::Key::Enter)});
  EXPECT_EQ(field.get<plum::TextField>().text, "");
}

TEST_F(RecipeTest, FileDialogsOpenAndSaveANote) {
  plum::testing_support::FakeFileDialogs dialogs;
  plum::guide::dialogs = &dialogs;
  build("recipe-file-dialogs");
  const auto buttons = all(root, [](flecs::entity e) { return e.has<plum::Button>(); });
  ASSERT_EQ(buttons.size(), 2U);
  const auto shows = [this](const std::string& wanted) {
    step();
    return static_cast<bool>(first([&](flecs::entity e) { return e.has<plum::TextVisual>() && text(e) == wanted; }));
  };
  EXPECT_TRUE(shows("Not saved"));
  click(center(buttons[0]));
  EXPECT_EQ(dialogs.asked, plum::FileDialogKind::Open);
  dialogs.cancel();
  EXPECT_TRUE(shows("Not saved"));
  click(center(buttons[0]));
  dialogs.choose({"/x/list.md"});
  EXPECT_TRUE(shows("Opened list.md"));

  click(center(buttons[1]));
  EXPECT_EQ(dialogs.askedFor.suggestedName, "note.txt");
  const std::filesystem::path file = std::filesystem::path{::testing::TempDir()} / "plum recipe note.txt";
  dialogs.choose({file});
  EXPECT_TRUE(shows("Saved"));
  EXPECT_GT(std::filesystem::file_size(file), 0U);
  std::filesystem::remove(file);
  click(center(buttons[1]));
  dialogs.answer({.outcome = plum::FileDialogOutcome::Unavailable, .message = "none here"});
  EXPECT_TRUE(shows("Cannot ask for a file: none here"));
  plum::guide::dialogs = nullptr;
}

TEST_F(RecipeTest, SettingsKeptInStatesFollowCodeAndTheUser) {
  build("recipe-bindings");
  const flecs::entity box = first([](flecs::entity e) { return e.has<plum::Checkbox>(); });
  const flecs::entity slider = first([](flecs::entity e) { return e.has<plum::Slider>(); });
  const flecs::entity status = first([](flecs::entity e) {
    return e.has<plum::TextVisual>() && text(e).starts_with("Volume");
  });
  ASSERT_TRUE(status.is_valid());
  EXPECT_EQ(text(status), "Volume 60 %");
  EXPECT_FLOAT_EQ(slider.get<plum::Slider>().value, 0.6F);
  // Mute sets the State only: the checkbox, the slider and the label follow.
  click(center(first([](flecs::entity e) { return e.has<plum::Button>(); })));
  EXPECT_FALSE(box.get<plum::Checkbox>().checked);
  EXPECT_TRUE(slider.has<plum::Hidden>());
  EXPECT_EQ(text(status), "Muted");
  // The user turns sound back on: the State follows, and so does everything else.
  click(center(box));
  EXPECT_FALSE(slider.has<plum::Hidden>());
  EXPECT_EQ(text(status), "Volume 60 %");
}

TEST_F(RecipeTest, TheTreeViewShowsTheSelectionAndLoadsAFolderWhenOpened) {
  build("tree-view");
  const flecs::entity tree = first([](flecs::entity e) { return e.has<plum::TreeView>(); });
  ASSERT_TRUE(tree.is_valid());
  const flecs::entity status = first([](flecs::entity e) {
    return e.has<plum::TextVisual>() && !e.parent().has<plum::TreeRow>() && text(e) == "button.cpp";
  });
  ASSERT_TRUE(status.is_valid());
  const auto labelOf = [](flecs::entity row) {
    flecs::entity label;
    row.children([&](flecs::entity c) {
      if (c.has<plum::TextVisual>() && !c.has<plum::TreeArrow>()) {
        label = c;
      }
    });
    return label;
  };
  // A click selects; the label follows.
  click(center(labelOf(plum::treeRow(tree, 2))));
  EXPECT_EQ(tree.get<plum::TreeView>().selected, 2U);
  EXPECT_EQ(text(status), "main.cpp");
  // "assets" has an arrow but no items yet: Right opens it and the handler adds them.
  step({press(plum::Key::Down), press(plum::Key::Down), press(plum::Key::Down), press(plum::Key::Down)});
  EXPECT_EQ(tree.get<plum::TreeView>().selected, 6U);
  step({press(plum::Key::Right)});
  step({press(plum::Key::Right)});
  EXPECT_EQ(tree.get<plum::TreeView>().selected, 8U);
  EXPECT_EQ(text(status), "icon.png");
  // Closed and opened again: loaded once.
  step({press(plum::Key::Left), press(plum::Key::Left)});
  step({press(plum::Key::Right)});
  EXPECT_EQ(tree.get<plum::TreeView>().items.size(), 9U);
}

TEST_F(RecipeTest, AListKeptInAStateAddsChecksOffAndRemovesRowsByKey) {
  build("recipe-list");
  const auto checks = [&] { return all(root, [](flecs::entity e) { return e.has<plum::Checkbox>(); }); };
  const auto labels = [&] {
    std::vector<std::string> result;
    for (const flecs::entity c : checks()) {
      result.push_back(c.get<plum::Checkbox>().label + (c.get<plum::Checkbox>().checked ? " (done)" : ""));
    }
    return result;
  };
  const flecs::entity left = first([](flecs::entity e) {
    return e.has<plum::TextVisual>() && text(e).ends_with(" left");
  });
  ASSERT_TRUE(left.is_valid());
  EXPECT_EQ(labels(), (std::vector<std::string>{"Buy milk", "Post the letter (done)", "Call the plumber"}));
  EXPECT_EQ(text(left), "2 left");
  const std::vector<flecs::entity> before = checks();

  // Typing an errand and Enter adds a row; the field is cleared.
  const flecs::entity field = first([](flecs::entity e) { return e.has<plum::TextField>(); });
  click(center(field));
  step({plum::TextEvent{U'T'}, plum::TextEvent{U'e'}, plum::TextEvent{U'a'}, press(plum::Key::Enter)});
  EXPECT_EQ(labels().back(), "Tea");
  EXPECT_EQ(field.get<plum::TextField>().text, "");
  EXPECT_EQ(text(left), "3 left");

  // Checking a row off changes its item in the list.
  click(center(before[0]));
  EXPECT_EQ(labels().front(), "Buy milk (done)");
  EXPECT_EQ(text(left), "2 left");

  // Its × removes the item and only its row; the others are the same entities.
  const flecs::entity remove = all(before[0].parent(), [](flecs::entity e) { return e.has<plum::Button>(); }).front();
  const glm::vec2 first = center(before[0]);
  const glm::vec2 second = center(before[1]);
  click(center(remove));
  const std::vector<flecs::entity> after = checks();
  ASSERT_EQ(after.size(), 3U);
  // The row below moves up into its place.
  EXPECT_GT(center(after[0]).y, first.y + 1.0F);
  EXPECT_LE(center(after[0]).y, second.y);
  for (int i = 0; i < 30; ++i) {
    step();
  }
  EXPECT_NEAR(center(after[0]).y, first.y, 0.01F);
  EXPECT_FALSE(before[0].is_alive());
  EXPECT_EQ(after[0], before[1]);
  EXPECT_EQ(after[1], before[2]);
  EXPECT_EQ(labels(), (std::vector<std::string>{"Post the letter (done)", "Call the plumber", "Tea"}));

  // The next row's × has the focus now: Enter removes that one too.
  step({press(plum::Key::Enter)});
  EXPECT_EQ(labels(), (std::vector<std::string>{"Call the plumber", "Tea"}));
}

TEST_F(RecipeTest, ALongListMakesTheRowsInViewSelectsAndDeletes) {
  build("recipe-long-list");
  const flecs::entity list = first([](flecs::entity e) { return e.has<plum::ListView>(); });
  const auto rows = [&] { return all(list, [](flecs::entity e) { return e.has<plum::ListRow>(); }); };
  const auto shows = [&](const std::string& label) {
    return first([&](flecs::entity e) { return e.has<plum::TextVisual>() && text(e) == label; }).is_valid();
  };
  EXPECT_LT(rows().size(), 30U);
  click(center(plum::listRow(list, 2)));
  step({plum::KeyEvent{plum::Key::Down, plum::KeyAction::Press, {.shift = true}}});
  EXPECT_TRUE(shows("2 selected"));
  step({press(plum::Key::Enter)});
  EXPECT_TRUE(shows("Opened Message 3"));
  click(center(first([](flecs::entity e) { return e.has<plum::Button>(); })));
  step();
  EXPECT_TRUE(shows("0 selected"));
  EXPECT_FALSE(plum::listRow(list, 3).is_valid());
  EXPECT_EQ(plum::listRow(list, 4).get<plum::ListRow>().index, 1U);
  EXPECT_LT(rows().size(), 30U);
}

TEST_F(RecipeTest, ATableSortsWhenAskedAndPlaysARow) {
  build("recipe-table");
  step();
  const flecs::entity table = first([](flecs::entity e) { return e.has<plum::TableView>(); });
  const auto place = [&](std::uint64_t key) { return plum::listRow(table, key).get<plum::ListRow>().index; };
  EXPECT_EQ(place(3), 2U);
  click(center(plum::tableHeader(table, 1)));
  step();
  EXPECT_EQ(place(3), 0U) << "the shortest first";
  click(center(plum::tableHeader(table, 1)));
  step();
  EXPECT_EQ(place(2), 0U);
  EXPECT_EQ(table.get<plum::TableView>().sort, (plum::TableSort{.column = 1, .descending = true}));
  click(center(plum::tableCell(table, 1, 0)));
  step({press(plum::Key::Enter)});
  EXPECT_TRUE(first([&](flecs::entity e) { return e.has<plum::TextVisual>() && text(e) == "Playing Nocturne"; }).is_valid());
}

TEST_F(RecipeTest, RowsOfATableAreAsHighAsTheirTexts) {
  build("table-rows");
  step();
  const flecs::entity table = first([](flecs::entity e) { return e.has<plum::TableView>(); });
  const auto height = [&](std::uint64_t key) { return plum::listRow(table, key).get<plum::LayoutRect>().size.y; };
  EXPECT_GT(height(2), height(1) * 1.5F) << "it wraps";
  EXPECT_LT(plum::tableHeader(table, 0).get<plum::LayoutRect>().size.x, 120.0F) << "as wide as the names";
}

TEST_F(RecipeTest, ACountInATableIsEditedAndHasToBeANumber) {
  build("table-editing");
  step();
  step();
  const flecs::entity table = first([](flecs::entity e) { return e.has<plum::TableView>(); });
  const auto shows = [&](const std::string& label) {
    return first([&](flecs::entity e) { return e.has<plum::TextVisual>() && text(e) == label; }).is_valid();
  };
  step({plum::TextEvent{U'7'}, plum::TextEvent{U'x'}, press(plum::Key::Enter)});
  step();
  EXPECT_TRUE(shows("A whole number, please"));
  step({press(plum::Key::Backspace), press(plum::Key::Enter)});
  step();
  EXPECT_FALSE(first([](flecs::entity e) { return e.has<plum::TextField>(); }).is_valid());
  EXPECT_TRUE(shows("7"));
  EXPECT_EQ(plum::tableCursor(table), (plum::TableCell{3, 1}));
}

TEST_F(RecipeTest, AModalDialogBlocksWhatIsBehindItUntilClosed) {
  build("recipe-modal");
  const flecs::entity field = first([](flecs::entity e) { return e.has<plum::TextField>(); });
  const flecs::entity status = first([](flecs::entity e) {
    return e.has<plum::TextVisual>() && text(e) == "Unsaved changes";
  });
  const flecs::entity dialog = first([](flecs::entity e) { return e.has<plum::Modal>(); });
  const std::vector<flecs::entity> buttons = all(dialog, [](flecs::entity e) { return e.has<plum::Button>(); });
  ASSERT_EQ(buttons.size(), 2U);
  // Focus moved into the dialog; Tab stays inside it.
  EXPECT_EQ(ui->focus().focused(), buttons[0]);
  step({press(plum::Key::Tab)});
  EXPECT_EQ(ui->focus().focused(), buttons[1]);
  step({press(plum::Key::Tab)});
  EXPECT_EQ(ui->focus().focused(), buttons[0]);
  // The text field behind it cannot be focused (the part the dialog does not cover either).
  click(at(field, {4, 4}));
  EXPECT_FALSE(field.has<plum::Focused>());
  EXPECT_TRUE(dialog.is_alive());
  // Escape asks to close; the recipe's close action removes the dialog.
  step({press(plum::Key::Escape)});
  EXPECT_FALSE(dialog.is_alive());
  EXPECT_EQ(text(status), "Still editing");
  step();
  click(at(field, {4, 4}));
  EXPECT_TRUE(field.has<plum::Focused>());
}

TEST_F(RecipeTest, AModalDialogClosesFromItsOwnButtons) {
  build("recipe-modal");
  const flecs::entity status = first([](flecs::entity e) {
    return e.has<plum::TextVisual>() && text(e) == "Unsaved changes";
  });
  const flecs::entity dialog = first([](flecs::entity e) { return e.has<plum::Modal>(); });
  const flecs::entity discard = all(dialog, [](flecs::entity e) { return e.has<plum::Button>(); }).back();
  click(center(discard));
  EXPECT_FALSE(dialog.is_alive());
  EXPECT_EQ(text(status), "Discarded");
}

}  // namespace
