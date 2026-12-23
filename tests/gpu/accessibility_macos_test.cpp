// SPDX-License-Identifier: MPL-2.0
// What AccessKit's adapter makes of the engine's tree on macOS: asks AppKit's accessibility
// elements of a real (hidden) window the questions VoiceOver asks, in this process. Needs a
// display like the GPU tests (label "gpu"), no GPU.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <CoreGraphics/CoreGraphics.h>
#include <flecs.h>
#include <fruit/fruit.h>
#include <glm/glm.hpp>

#include "mocks.hpp"
#include "objc.hpp"
#include "plum/accessibility/accessibility_component.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "plum/platform/window_component.hpp"
#include "plum/text/slug_font_data.hpp"

namespace {

using namespace plum;
using detail::nsString;
using detail::send;
using ::testing::_;

struct Range {  // NSRange
  unsigned long location;
  unsigned long length;
  friend bool operator==(const Range&, const Range&) = default;
};

fruit::Component<IWindow, IAccessibility> getComponent() {
  return fruit::createComponent()
      .registerProvider([] { return WindowConfig{.title = "reader", .width = 400, .height = 300, .visible = false}; })
      .install(getWindowComponent)
      .install(getAccessibilityComponent);
}

std::shared_ptr<SlugFont> load(const char* name) {
  return std::make_shared<SlugFont>(FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts" / name});
}

std::string toString(id text) { return text != nullptr ? send<const char*>(text, "UTF8String") : "(nil)"; }

class MacReaderTest : public ::testing::Test {
 protected:
  void SetUp() override {
    font->setFallbacks({load("NotoSansHebrew-Regular.ttf")});
    ON_CALL(renderer, font(_)).WillByDefault([this](FontId) { return font; });
    ON_CALL(renderer, viewportSize()).WillByDefault(::testing::Return(glm::vec2{400, 300}));
    ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(window->contentScale()));
    ui.setAccessibility(access);
  }
  void frames(int count = 2) {
    for (int i = 0; i < count; ++i) {
      ui.update(root, {.pointer = {}, .window = window}, renderer);
    }
  }
  // The elements with `role` below the window's view, as an assistive program walks them.
  std::vector<id> elements(const std::string& role) {
    std::vector<id> found;
    collect(send<id>(static_cast<id>(window->nativeHandle().window), "contentView"), role, found);
    return found;
  }
  // The field's element, after the reader connected (its first question does that).
  id fieldElement(const char* role) {
    (void)elements(role);
    frames();
    EXPECT_TRUE(access->active());
    const std::vector<id> found = elements(role);
    EXPECT_EQ(found.size(), 1U);
    return found.empty() ? nullptr : found.front();
  }
  flecs::entity makeField(const std::string& content, TextField options) {
    options.text = content;
    const flecs::entity field = spawn(root, Transform2D{.position = {20, 30}}, LayoutContainer{},
                                      LayoutItem{SizeRule::fixed(136), SizeRule::fixed(80)}, std::move(options));
    frames();
    return field;
  }
  static std::string text(id element, Range range) {
    return toString(send<id>(element, "accessibilityStringForRange:", range));
  }

  detail::AutoreleasePool pool;
  fruit::Injector<IWindow, IAccessibility> injector{getComponent};
  IWindow* window = injector.get<IWindow*>();
  IAccessibility* access = injector.get<IAccessibility*>();
  std::shared_ptr<SlugFont> font = load("Inter-Regular.ttf");
  ::testing::NiceMock<testing_support::MockRenderer> renderer;
  flecs::world world;
  UiSystem ui{world, nullptr};
  flecs::entity root = world.entity().set<Transform2D>({});

 private:
  static void collect(id element, const std::string& role, std::vector<id>& found) {
    const id children = send<id>(element, "accessibilityChildren");
    const auto count = children != nullptr ? send<unsigned long>(children, "count") : 0;
    for (unsigned long i = 0; i < count; ++i) {
      const id child = send<id>(children, "objectAtIndex:", i);
      if (toString(send<id>(child, "accessibilityRole")) == role) {
        found.push_back(child);
      }
      collect(child, role, found);
    }
  }
};

TEST_F(MacReaderTest, AFieldIsReadByCharactersWordsAndLines) {
  const flecs::entity field = makeField("one two three four five\n\u05E9\u05DC\u05D5\u05DD \U0001F44D ok", {.multiline = true, .rows = 4});
  const id element = fieldElement("AXTextArea");
  ASSERT_NE(element, nullptr);
  EXPECT_EQ(toString(send<id>(element, "accessibilityValue")), field.get<TextField>().text);
  // In UTF-16: the emoji are two.
  EXPECT_EQ(send<long>(element, "accessibilityNumberOfCharacters"), 34);
  EXPECT_EQ(text(element, {4, 3}), "two");
  EXPECT_EQ(text(element, {24, 4}), "\u05E9\u05DC\u05D5\u05DD");
  EXPECT_EQ(send<Range>(element, "accessibilityRangeForIndex:", 29L), (Range{29, 2})) << "the emoji whole";
  EXPECT_EQ(send<long>(element, "accessibilityLineForIndex:", 0L), 0);
  const long last = send<long>(element, "accessibilityLineForIndex:", 24L);
  EXPECT_EQ(last, static_cast<long>(field.get<TextFieldState>().lines.size()) - 1);
  EXPECT_EQ(send<Range>(element, "accessibilityRangeForLine:", last), (Range{24, 10}));
}

TEST_F(MacReaderTest, TheSelectionGoesBothWays) {
  const flecs::entity field = makeField("one two three four five", {.multiline = true, .rows = 4});
  const id element = fieldElement("AXTextArea");
  ASSERT_NE(element, nullptr);
  EXPECT_EQ(send<Range>(element, "accessibilitySelectedTextRange"), (Range{23, 0}));
  send(element, "setAccessibilitySelectedTextRange:", Range{4, 9});
  frames();
  EXPECT_EQ(field.get<TextFieldState>().editor.selectedText(), "two three");
  EXPECT_EQ(send<Range>(element, "accessibilitySelectedTextRange"), (Range{4, 9}));
  EXPECT_EQ(toString(send<id>(element, "accessibilitySelectedText")), "two three");
  // Typed over it: the runs that changed reach AccessKit, the others are there still.
  field.ensure<TextFieldState>().editor.insert("2");
  frames();
  EXPECT_EQ(toString(send<id>(element, "accessibilityValue")), "one 2 four five");
  // Out of the tree and back in: AccessKit has forgotten the runs, all are sent again.
  field.add<Hidden>();
  frames();
  EXPECT_TRUE(elements("AXTextArea").empty());
  field.remove<Hidden>();
  frames();
  ASSERT_EQ(elements("AXTextArea").size(), 1U);
  EXPECT_EQ(toString(send<id>(elements("AXTextArea").front(), "accessibilityValue")), "one 2 four five");
}

#if defined(__arm64__)  // large structs come back another way on x86_64
TEST_F(MacReaderTest, CharactersStandWhereTheyAreDrawn) {
  const flecs::entity field = makeField("abc def", {.textSize = 16});
  const id element = fieldElement("AXTextField");
  ASSERT_NE(element, nullptr);
  const auto whole = send<CGRect>(element, "accessibilityFrame");
  const auto word = send<CGRect>(element, "accessibilityFrameForRange:", Range{4, 3});
  const TextField& state = field.get<TextField>();
  const float before = caretX(*font, state.text, state.textSize, 4);
  const float after = caretX(*font, state.text, state.textSize, 7);
  EXPECT_NEAR(word.origin.x - whole.origin.x, state.padding.x + before, 1.0);
  EXPECT_NEAR(word.size.width, after - before, 1.0);
  EXPECT_GT(word.origin.y, whole.origin.y);
  EXPECT_LT(word.origin.y + word.size.height, whole.origin.y + whole.size.height);
}
#endif

TEST_F(MacReaderTest, APasswordStaysOne) {
  makeField("secret", {.password = true});
  const id element = fieldElement("AXTextField");
  ASSERT_NE(element, nullptr);
  std::string bullets;
  for (int i = 0; i < 6; ++i) {
    bullets += "\u2022";
  }
  EXPECT_EQ(toString(send<id>(element, "accessibilityValue")), bullets);
  EXPECT_EQ(text(element, {0, 6}), bullets);
}

TEST_F(MacReaderTest, WhatIsAskedForScrollsIntoView) {
  const flecs::entity list = spawn(root, Transform2D{}, LayoutContainer{.direction = LayoutDirection::Column},
                                   LayoutItem{SizeRule::fixed(200), SizeRule::fixed(100)}, ScrollContainer{.smooth = false});
  for (int i = 0; i < 10; ++i) {
    makeButton(list, "Row " + std::to_string(i)).set<LayoutItem>({SizeRule::fixed(150), SizeRule::fixed(40)});
  }
  (void)elements("AXButton");
  frames(3);
  const std::vector<id> rows = elements("AXButton");
  ASSERT_EQ(rows.size(), 10U);
  const id actions = send<id>(rows[7], "accessibilityActionNames");
  ASSERT_NE(send<signed char>(actions, "containsObject:", nsString("AXScrollToVisible")), 0);
  send(rows[7], "accessibilityPerformAction:", nsString("AXScrollToVisible"));
  frames(3);
  EXPECT_EQ(list.get<ScrollState>().offset.y, 220.0F);
}

TEST_F(MacReaderTest, TextIsRead) {
  spawn(root, Transform2D{.position = {20, 30}}, TextVisual{.text = "three files left"});
  frames();
  const id element = fieldElement("AXStaticText");
  ASSERT_NE(element, nullptr);
  EXPECT_EQ(toString(send<id>(element, "accessibilityValue")), "three files left");
}

}  // namespace
