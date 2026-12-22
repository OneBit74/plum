// SPDX-License-Identifier: MPL-2.0
// Named themes (plum/ecs/themes.hpp): the list, switching, and keeping it between runs.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "plum/ecs/after_events.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/themes.hpp"
#include "plum/ecs/ui.hpp"

namespace {

using namespace plum;
using ::testing::ElementsAre;

constexpr glm::vec4 kRed{1.0F, 0.1F, 0.1F, 1.0F};

Theme withAccent(glm::vec4 color, Theme theme = Theme::dark()) {
  theme.set(ThemeColor::Accent, color);
  return theme;
}

std::vector<std::string> namesOf(const flecs::world& world) {
  std::vector<std::string> names;
  for (const NamedTheme& entry : themesOf(world).list) {
    names.push_back(entry.name);
  }
  return names;
}

class ThemesTest : public ::testing::Test {
 protected:
  flecs::world world;
  UiSystem ui{world};
};

TEST_F(ThemesTest, StartWithDarkAndLight) {
  EXPECT_THAT(namesOf(world), ElementsAre("Dark", "Light"));
  EXPECT_EQ(currentTheme(world), "Dark");
  EXPECT_TRUE(useTheme(world, "Light"));
  EXPECT_EQ(themeOf(world), Theme::light());
  EXPECT_EQ(currentTheme(world), "Light");
  EXPECT_FALSE(useTheme(world, "None"));
  EXPECT_EQ(currentTheme(world), "Light");
}

TEST_F(ThemesTest, AddedAndChangedThemes) {
  EXPECT_FALSE(setTheme(world, "", Theme::dark()));
  ASSERT_TRUE(setTheme(world, "Red", withAccent(kRed)));
  EXPECT_THAT(namesOf(world), ElementsAre("Dark", "Light", "Red"));
  EXPECT_EQ(currentTheme(world), "Dark") << "adding does not switch";
  useTheme(world, "Red");
  EXPECT_EQ(themeOf(world)[ThemeColor::Accent], kRed);
  // The shown theme follows its entry, and the entry what is shown.
  setTheme(world, "Red", withAccent({0, 1, 0, 1}));
  EXPECT_EQ(themeOf(world)[ThemeColor::Accent], glm::vec4(0, 1, 0, 1));
  changeCurrentTheme(world, withAccent({0, 0, 1, 1}));
  EXPECT_EQ((*findTheme(world, "Red"))[ThemeColor::Accent], glm::vec4(0, 0, 1, 1));
  EXPECT_EQ(currentTheme(world), "Red");
  EXPECT_EQ(*findTheme(world, "Dark"), Theme::dark());
}

TEST_F(ThemesTest, AThemeTheApplicationSetItselfHasNoName) {
  world.set<Theme>(Theme::light());
  EXPECT_EQ(currentTheme(world), "Light") << "found by its values";
  world.set<Theme>(withAccent(kRed));
  EXPECT_EQ(currentTheme(world), "");
  changeCurrentTheme(world, withAccent({0, 1, 0, 1}));
  EXPECT_EQ(themeOf(world)[ThemeColor::Accent], glm::vec4(0, 1, 0, 1));
  EXPECT_EQ(themesOf(world), Themes{}) << "the named ones stay";
}

TEST_F(ThemesTest, ACopyWithTheSameValuesIsTheOneUsed) {
  setTheme(world, "Copy", Theme::dark());
  useTheme(world, "Copy");
  EXPECT_EQ(currentTheme(world), "Copy");
  useTheme(world, "Dark");
  EXPECT_EQ(currentTheme(world), "Dark");
}

TEST_F(ThemesTest, RenameAndRemove) {
  EXPECT_FALSE(renameTheme(world, "Dark", "Light")) << "taken";
  EXPECT_FALSE(renameTheme(world, "Dark", ""));
  EXPECT_FALSE(renameTheme(world, "None", "Some"));
  ASSERT_TRUE(renameTheme(world, "Dark", "Night"));
  EXPECT_EQ(currentTheme(world), "Night");
  ASSERT_TRUE(removeTheme(world, "Night"));
  EXPECT_EQ(currentTheme(world), "Light") << "the shown one was removed: the next is shown";
  EXPECT_EQ(themeOf(world), Theme::light());
  EXPECT_FALSE(removeTheme(world, "Light")) << "the last one stays";
  EXPECT_FALSE(removeTheme(world, "None"));
}

TEST_F(ThemesTest, SeveralChangesInOneEventHandler) {
  world.set<Theme>(Theme::dark());
  const flecs::entity button = world.entity().set<Transform2D>({});
  button.observe<Click>([](flecs::entity self, Click&) {
    flecs::world ecs = self.world();
    setTheme(ecs, "Red", withAccent(kRed));
    setTheme(ecs, "Blue", withAccent({0, 0, 1, 1}));
    EXPECT_TRUE(useTheme(ecs, "Red"));
  });
  button.emit<Click>({});
  EXPECT_THAT(namesOf(world), ElementsAre("Dark", "Light", "Red", "Blue"));
  EXPECT_EQ(currentTheme(world), "Red");
}

TEST(KeepThemesTest, ChangesComeBackAndTheCodesOwnValuesAreNotFrozen) {
  SettingsStore store;
  Theme changed = withAccent(kRed, Theme::light());
  changed.windowRadius = 3.25F;
  {
    flecs::world world;
    UiSystem ui{world};
    setTheme(world, "Brand", withAccent({0, 1, 0, 1}));
    keepThemes(world, store);
    setTheme(world, "Mine; a=b", changed);
    setTheme(world, "Light", changed);
    useTheme(world, "Mine; a=b");
  }
  flecs::world world;
  UiSystem ui{world};
  setTheme(world, "Brand", withAccent({0, 0, 1, 1}));  // a new version of the application
  keepThemes(world, store);
  EXPECT_THAT(namesOf(world), ElementsAre("Dark", "Light", "Brand", "Mine; a=b"));
  EXPECT_EQ(currentTheme(world), "Mine; a=b");
  EXPECT_EQ(themeOf(world), changed);
  EXPECT_EQ(*findTheme(world, "Light"), changed);
  EXPECT_EQ((*findTheme(world, "Brand"))[ThemeColor::Accent], glm::vec4(0, 0, 1, 1)) << "not saved: it was not changed";
}

TEST(KeepThemesTest, ADamagedValueKeepsTheDefaultAndNothingSavedLeavesTheTheme) {
  SettingsStore store;
  store.set("themes/changed", std::vector<std::string>{"Odd", "Lost"});
  store.setValue("themes/theme/Odd", "Accent=1 0 0 1;Text=what;Unknown=3;textSize=20;junk");
  store.setValue("themes/used", "Lost");
  flecs::world world;
  UiSystem ui{world};
  keepThemes(world, store);
  EXPECT_THAT(namesOf(world), ElementsAre("Dark", "Light", "Odd"));
  EXPECT_EQ(currentTheme(world), "Dark");
  const Theme odd = *findTheme(world, "Odd");
  EXPECT_EQ(odd[ThemeColor::Accent], glm::vec4(1, 0, 0, 1));
  EXPECT_EQ(odd[ThemeColor::Text], Theme::dark()[ThemeColor::Text]);
  EXPECT_EQ(odd.textSize, 20.0F);
}

}  // namespace
