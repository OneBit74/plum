// SPDX-License-Identifier: MPL-2.0
// The Inspector's Theme panel (plum/dev/src/theme_panel.cpp): the application's named
// themes chosen, added, renamed, edited and deleted, each as an undo step.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "plum/dev/dev_mode.hpp"

#if PLUM_DEV_TOOLS

#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "plum/dev/inspector_parts.hpp"
#include "plum/ecs/after_events.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "ids.hpp"
#include "fake_windows.hpp"
#include "mocks.hpp"
#include "panel_parts.hpp"
#include "theme_panel.hpp"

namespace {

using namespace plum;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::NiceMock;
using ::testing::Return;

using testing_support::FakeClipboard;

class ThemePanelTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600}));
    ON_CALL(renderer, contentScale()).WillByDefault(Return(1.0F));
    ON_CALL(renderer, addSurface(_)).WillByDefault([this](IWindow&) { return testing_support::next(lastSurface); });
    ui.setWindowSystem(&system, &mainWindow);
    dev::install(ui, {.clipboard = &clipboard});
    dev::setEnabled(ui, true);
    frame();
    // The Theme tab in front.
    dev::inspectorWindow(ui).world().each([](flecs::entity e, Tabs& tabs) {
      if (const auto at = std::ranges::find(tabs.keys, std::string{"theme"}); at != tabs.keys.end()) {
        tabs.selected = static_cast<int>(at - tabs.keys.begin());
        e.modified<Tabs>();
      }
    });
    frame();
    frame();
  }
  void frame() {
    ui.update(root, {}, renderer);
    ui.draw(root, renderer);
  }
  // Something the user does in the Inspector (in its next update, as input would be).
  void act(std::function<void()> action) {
    afterEvents(dev::inspectorWindow(ui).world(), std::move(action));
    frame();
    frame();
  }
  void press(const std::string& label) {
    flecs::entity found;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const Button& button) {
      bool shown = true;
      for (flecs::entity p = e; p.is_valid() && p.id() != 0; p = p.parent()) {
        shown = shown && !p.has<Hidden>();
      }
      if (shown && button.label.is_alive() && button.label.get<TextVisual>().text == label) {
        found = e;
      }
    });
    ASSERT_TRUE(found.is_valid()) << label;
    act([found] { found.emit<Click>({}); });
  }
  void pick(std::string_view role, glm::vec4 color) {
    const flecs::entity picker = dev::themeEditor(ui, role);
    act([picker, color] { picker.emit<ColorChanged>({color}); });
  }
  void typeName(const std::string& name) {
    flecs::entity field;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const TextField& text) {
      if (text.placeholder == "Name" && e.parent() == dev::themeList(ui).parent()) {
        field = e;
      }
    });
    ASSERT_TRUE(field.is_valid());
    act([field, name = std::string{name}] {
      field.ensure<TextField>().text = name;
      field.emit<TextSubmitted>();
    });
  }
  void undo() {
    dev::undoStack(ui)->undo();
    frame();
  }
  void redo() {
    dev::undoStack(ui)->redo();
    frame();
  }
  [[nodiscard]] std::vector<std::string> options() const { return dev::themeList(ui).get<Dropdown>().options; }
  [[nodiscard]] int selected() const { return dev::themeList(ui).get<Dropdown>().selected; }

  static constexpr glm::vec4 kRed{1.0F, 0.0F, 0.0F, 1.0F};
  NiceMock<testing_support::MockRenderer> renderer;
  NiceMock<testing_support::MockWindow> mainWindow;
  testing_support::FakeWindowSystem system;
  FakeClipboard clipboard;
  SurfaceId lastSurface{0};
  flecs::world world;
  UiSystem ui{world};
  flecs::entity root = world.entity().set<Transform2D>({});
};

TEST_F(ThemePanelTest, ShowsAndSwitchesTheApplicationsThemes) {
  EXPECT_THAT(options(), ElementsAre("Dark", "Light"));
  EXPECT_EQ(selected(), 0);
  EXPECT_EQ(dev::themeEditor(ui, "Accent").get<ColorPicker>().color, Theme::dark()[ThemeColor::Accent]);
  EXPECT_FALSE(dev::themeEditor(ui, "Nothing").is_valid());

  act([list = dev::themeList(ui)] { list.emit<SelectionChanged>({1}); });
  EXPECT_EQ(themeOf(world), Theme::light());
  EXPECT_EQ(dev::themeEditor(ui, "Text").get<ColorPicker>().color, Theme::light()[ThemeColor::Text]);
  EXPECT_NE(themeOf(dev::inspectorWindow(ui).world()), Theme::light()) << "the Inspector keeps its own look";
  undo();
  EXPECT_EQ(themeOf(world), Theme::dark());
  EXPECT_EQ(selected(), 0);

  // The application switches: the panel follows.
  useTheme(world, "Light");
  frame();
  EXPECT_EQ(selected(), 1);
}

TEST_F(ThemePanelTest, EveryValueHasAnEditorAndEditsAreUndoSteps) {
  for (std::size_t i = 0; i < static_cast<std::size_t>(ThemeColor::Count); ++i) {
    EXPECT_TRUE(dev::themeEditor(ui, themeColorName(static_cast<ThemeColor>(i))).is_valid()) << i;
  }
  const std::size_t steps = dev::undoStack(ui)->undoCount();
  pick("Accent", {0.5F, 0, 0, 1});
  pick("Accent", kRed);  // a drag goes on: one step
  EXPECT_EQ(themeOf(world)[ThemeColor::Accent], kRed);
  EXPECT_EQ((*findTheme(world, "Dark"))[ThemeColor::Accent], kRed);
  EXPECT_EQ(dev::undoStack(ui)->undoCount(), steps + 1);
  EXPECT_EQ(dev::undoStack(ui)->undoLabel().get(), "Change Dark.Accent");

  act([field = dev::themeEditor(ui, "windowRadius")] { field.emit<ValueChanged>({2.0F}); });
  EXPECT_EQ(themeOf(world).windowRadius, 2.0F);
  undo();
  EXPECT_EQ(themeOf(world).windowRadius, 10.0F);
  EXPECT_EQ(dev::themeEditor(ui, "windowRadius").get<NumberField>().value, 10.0F);
  undo();
  EXPECT_EQ(themeOf(world), Theme::dark());
  EXPECT_EQ(*findTheme(world, "Dark"), Theme::dark());
  redo();
  EXPECT_EQ(themeOf(world)[ThemeColor::Accent], kRed);
}

TEST_F(ThemePanelTest, ATranslucentColorShowsSquaresBehindItsSwatch) {
  const auto swatchOf = [&](glm::vec4 color) {
    flecs::entity found;
    dev::inspectorWindow(ui).world().query_builder().with<dev::SwatchColor>().build().each([&](flecs::entity e) {
      if (e.get<BoxVisual>().color == color) {
        found = e.parent();
      }
    });
    return found;
  };
  const auto squares = [](flecs::entity inside) {
    bool shown = false;
    inside.children([&](flecs::entity c) { shown = shown || (c.has<dev::SwatchSquares>() && !c.has<Hidden>()); });
    return shown;
  };
  constexpr glm::vec4 kOpaque{0.11F, 0.22F, 0.33F, 1.0F};
  constexpr glm::vec4 kTranslucent{0.11F, 0.22F, 0.33F, 0.5F};
  pick("Accent", kOpaque);
  ASSERT_TRUE(swatchOf(kOpaque).is_valid());
  EXPECT_FALSE(squares(swatchOf(kOpaque)));
  pick("Accent", kTranslucent);
  ASSERT_TRUE(swatchOf(kTranslucent).is_valid());
  EXPECT_TRUE(squares(swatchOf(kTranslucent)));
  // Drawn over the squares: at the same z a path would cover a box.
  swatchOf(kTranslucent).children([&](flecs::entity part) {
    if (part.has<dev::SwatchSquares>()) {
      swatchOf(kTranslucent).children([&](flecs::entity color) {
        if (color.has<dev::SwatchColor>()) {
          EXPECT_GT(effectiveDrawOrder(color).z, effectiveDrawOrder(part).z);
        }
      });
    }
  });
  // The color covers the swatch within its border.
  const glm::vec2 size = swatchOf(kTranslucent).get<LayoutRect>().size;
  EXPECT_EQ(size, (glm::vec2{34, 16}));
}

TEST_F(ThemePanelTest, ThemesAreAddedRenamedAndDeleted) {
  press("New");
  EXPECT_THAT(options(), ElementsAre("Dark", "Light", "New theme"));
  EXPECT_EQ(selected(), 2);
  pick("Accent", kRed);
  EXPECT_EQ(*findTheme(world, "Dark"), Theme::dark()) << "only the new one changes";
  press("New");
  EXPECT_EQ(currentTheme(world), "New theme 2");
  EXPECT_EQ(themeOf(world)[ThemeColor::Accent], kRed) << "a copy of the shown one";

  typeName("Light");  // taken
  EXPECT_EQ(currentTheme(world), "New theme 2");
  typeName("Sunset");
  EXPECT_THAT(options(), ElementsAre("Dark", "Light", "New theme", "Sunset"));
  undo();
  EXPECT_EQ(currentTheme(world), "New theme 2");
  redo();
  press("Delete");
  EXPECT_THAT(options(), ElementsAre("Dark", "Light", "New theme"));
  EXPECT_EQ(currentTheme(world), "New theme");
  undo();
  EXPECT_EQ(currentTheme(world), "Sunset");
  EXPECT_EQ(themeOf(world)[ThemeColor::Accent], kRed);
}

TEST_F(ThemePanelTest, TheApplicationsOwnThemeCanBeEditedAndNamed) {
  Theme own = Theme::dark();
  own.set(ThemeColor::Window, {0, 0.2F, 0.4F, 1});
  world.set<Theme>(own);
  frame();
  EXPECT_EQ(selected(), -1);
  pick("Accent", kRed);
  own.set(ThemeColor::Accent, kRed);
  EXPECT_EQ(themeOf(world), own);
  EXPECT_THAT(options(), ElementsAre("Dark", "Light"));
  typeName("Brand");
  EXPECT_EQ(currentTheme(world), "Brand");
  EXPECT_EQ(*findTheme(world, "Brand"), own);
}

TEST_F(ThemePanelTest, AnUndoKeepsWhatTheApplicationChangedMeanwhile) {
  pick("Accent", kRed);
  Theme theme = themeOf(world);
  theme.set(ThemeColor::Text, {0, 1, 0, 1});
  changeCurrentTheme(world, theme);
  undo();
  EXPECT_EQ(themeOf(world)[ThemeColor::Accent], Theme::dark()[ThemeColor::Accent]);
  EXPECT_EQ(themeOf(world)[ThemeColor::Text], glm::vec4(0, 1, 0, 1));
}

TEST_F(ThemePanelTest, AThemeIsCopiedAsCode) {
  press("New");
  pick("Accent", {1.0F, 0.25F, 0.0F, 1.0F});
  press("Copy C++");
  EXPECT_EQ(clipboard.text,
            "plum::Theme theme = plum::Theme::dark();\n"
            "theme.set(plum::ThemeColor::Accent, {1.0F, 0.25F, 0.0F, 1.0F});\n"
            "plum::setTheme(world, \"New theme\", theme);\n");
  Theme light = Theme::light();
  light.controlRadius = 0.0F;
  EXPECT_EQ(dev::themeCode("A \"b\"", light),
            "plum::Theme theme = plum::Theme::light();\n"
            "theme.controlRadius = 0.0F;\n"
            "plum::setTheme(world, \"A \\\"b\\\"\", theme);\n");
  EXPECT_THAT(dev::themeCode("A", light, {"Fantasy", "Round"}),
              ::testing::EndsWith("plum::setTheme(world, \"A\", theme);\n"
                                  "plum::setThemeTemplateGroups(world, \"A\", {\"Fantasy\", \"Round\"});\n"));
}

TEST_F(ThemePanelTest, AThemesTemplateGroupsAreChosen) {
  const auto box = [&](const std::string& label) {
    flecs::entity found;
    dev::inspectorWindow(ui).world().each([&](flecs::entity e, const Checkbox& c) { found = c.label == label ? e : found; });
    return found;
  };
  const auto toggle = [&](const std::string& label) {
    const flecs::entity e = box(label);
    ASSERT_TRUE(e.is_valid()) << label;
    act([e] { e.emit<Click>({}); });
  };
  const auto groups = [&] { return themesOf(world).list.front().templateGroups; };
  const flecs::entity fantasy = makeTemplateGroup(world, "Fantasy");
  makeTemplateGroup(world, "Round");
  frame();
  frame();
  ASSERT_TRUE(box("Fantasy").is_valid());
  EXPECT_FALSE(box("Fantasy").get<Checkbox>().checked);
  toggle("Round");
  toggle("Fantasy");
  EXPECT_THAT(groups(), ElementsAre("Round", "Fantasy"));
  EXPECT_TRUE(isTemplateGroupEnabled(fantasy));
  EXPECT_TRUE(box("Fantasy").get<Checkbox>().checked);
  undo();
  frame();
  EXPECT_THAT(groups(), ElementsAre("Round"));
  EXPECT_FALSE(isTemplateGroupEnabled(fantasy));
  EXPECT_FALSE(box("Fantasy").get<Checkbox>().checked);
  redo();
  toggle("Round");
  EXPECT_THAT(groups(), ElementsAre("Fantasy"));
  press("Copy C++");
  EXPECT_THAT(clipboard.text, ::testing::HasSubstr("setThemeTemplateGroups(world, \"Dark\", {\"Fantasy\"})"));

  // Another theme shows its own, also a name without a group.
  setThemeTemplateGroups(world, "Light", {"Gone"});
  act([list = dev::themeList(ui)] { list.emit<SelectionChanged>({1}); });
  EXPECT_FALSE(box("Fantasy").get<Checkbox>().checked);
  ASSERT_TRUE(box("Gone (there is none)").is_valid());
  EXPECT_TRUE(box("Gone (there is none)").get<Checkbox>().checked);
  toggle("Gone (there is none)");
  EXPECT_FALSE(box("Gone (there is none)").is_valid());

  // One the program set itself is in no list.
  Theme own = Theme::light();
  own.set(ThemeColor::Accent, kRed);
  world.set<Theme>(own);
  frame();
  frame();
  toggle("Fantasy");
  EXPECT_FALSE(box("Fantasy").get<Checkbox>().checked);
  EXPECT_THAT(groups(), ElementsAre("Fantasy"));
}

}  // namespace

#endif  // PLUM_DEV_TOOLS
