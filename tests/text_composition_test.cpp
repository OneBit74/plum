// SPDX-License-Identifier: MPL-2.0
// Text composed by an input method: what windows report (UTF-16, keys the input method
// used), and what a text field does with it: shown at the caret, in the text once accepted.
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "plum/ecs/after_events.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "fake_windows.hpp"
#include "text_input.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;
using ::testing::_;

TEST(TextInputTest, CompositionsBecomeUtf8WithTheCaretInBytes) {
  EXPECT_EQ(detail::compositionEvent(u"", 0), CompositionEvent{});
  EXPECT_EQ(detail::compositionEvent(u"a\u00E9\u304B", 2), (CompositionEvent{"a\xC3\xA9\xE3\x81\x8B", 3}));
  EXPECT_EQ(detail::compositionEvent(u"ab", 9), (CompositionEvent{"ab", 2}));  // past the end
  // U+20BB7 is a surrogate pair; a caret between its halves goes before it.
  EXPECT_EQ(detail::compositionEvent(u"x\U00020BB7", 3), (CompositionEvent{"x\xF0\xA0\xAE\xB7", 5}));
  EXPECT_EQ(detail::compositionEvent(u"x\U00020BB7", 2), (CompositionEvent{"x\xF0\xA0\xAE\xB7", 1}));
  // Half a pair.
  const std::u16string half{u'x', static_cast<char16_t>(0xD842)};
  EXPECT_EQ(detail::compositionEvent(half, 2), (CompositionEvent{"x\xEF\xBF\xBD", 4}));
}

TEST(TextInputTest, KeysTheInputMethodUsedAreTakenOutOrFollowTheText) {
  const KeyEvent before{.key = Key::A};
  const KeyEvent left{.key = Key::Left};
  const KeyEvent released{.key = Key::A, .action = KeyAction::Release};
  const std::vector<InputEvent> reported{before, left, released, CompositionEvent{}, TextEvent{U'x'}};
  std::vector<InputEvent> events = reported;
  detail::settleKeyPresses(events, 1, false);
  EXPECT_EQ(events, (std::vector<InputEvent>{before, released, CompositionEvent{}, TextEvent{U'x'}}));
  events = reported;
  detail::settleKeyPresses(events, 1, true);
  EXPECT_EQ(events, (std::vector<InputEvent>{before, released, CompositionEvent{}, TextEvent{U'x'}, left}));
  detail::settleKeyPresses(events, 99, true);  // nothing after that
  EXPECT_EQ(events.size(), 5U);
}

class TextCompositionTest : public testing_support::UiFixture {
 protected:
  TextCompositionTest() {
    font = std::make_shared<SlugFont>(FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts/Inter-Regular.ttf"},
                                      U"abcdefghijklmnopqrstuvwxyz ");
    ON_CALL(renderer, font(_)).WillByDefault([this](FontId) { return font; });
    ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(1.0F));
    ON_CALL(renderer, drawText(_)).WillByDefault([this](const Text& text) { drawn.emplace_back(text.utf8); });
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const Box& drawnBox) { boxes.push_back(drawnBox); });
    setShortcutStyle(world, ShortcutStyle::Standard);
  }

  flecs::entity makeField(TextField field = {}) {
    if (!box.is_valid()) {
      box = spawn(root, Transform2D{.position = {100, 100}}, LayoutContainer{});
    }
    const flecs::entity made = spawn(box, LayoutItem{SizeRule::fixed(120), SizeRule::fit()}, std::move(field));
    made.observe<TextChanged>([this] { ++changes; });
    made.observe<TextSubmitted>([this] { ++submits; });
    return made;
  }
  void step(std::vector<InputEvent> events = {}, PointerState pointer = {}) {
    pointer.inside = true;
    ui.update(root, {.pointer = std::move(pointer), .events = events, .seconds = 0.0F, .window = &window}, renderer);
    drawn.clear();
    boxes.clear();
    ui.draw(root, renderer);
  }
  void edit(flecs::entity e, std::string text) {
    ui.focus().focus(e);
    e.ensure<TextField>().editor.setText(std::move(text));
    step();
  }
  // The underline of a composition: the only flat box drawn.
  [[nodiscard]] std::optional<Box> underline() const {
    const auto found = std::ranges::find_if(boxes, [](const Box& b) { return b.size.y < 2.0F && b.size.x > 2.0F; });
    return found != boxes.end() ? std::optional{*found} : std::nullopt;
  }
  static const TextField& state(flecs::entity e) { return e.get<TextField>(); }

  std::shared_ptr<SlugFont> font;
  testing_support::FakeWindow window{WindowConfig{}, 1.0F};
  flecs::entity box;
  std::vector<std::string> drawn;
  std::vector<Box> boxes;
  int changes{0};
  int submits{0};
};

TEST_F(TextCompositionTest, IsShownAtTheCaretButNotInTheTextUntilAccepted) {
  const flecs::entity field = makeField();
  edit(field, "ab");
  field.ensure<TextField>().editor.moveTo(1, false);
  step({CompositionEvent{"xyz", 2}});
  EXPECT_EQ(state(field).text(), "ab");
  EXPECT_EQ(changes, 0);
  EXPECT_EQ(textFieldDisplayText(state(field)), "axyzb");
  EXPECT_EQ(textFieldShownCaret(state(field)), 3U);
  EXPECT_EQ(textFieldToDisplay(state(field), 2), 5U);    // after the b
  EXPECT_EQ(textFieldFromDisplay(state(field), 2), 1U);  // inside: where it was started
  EXPECT_EQ(textFieldFromDisplay(state(field), 5), 2U);
  EXPECT_TRUE(std::ranges::contains(drawn, std::string{"axyzb"}));
  ASSERT_TRUE(underline().has_value());
  EXPECT_NEAR(underline()->size.x, caretX(*font, "axyzb", state(field).size, 4) - caretX(*font, "axyzb", state(field).size, 1), 0.01F);

  step({CompositionEvent{}, TextEvent{U'Q'}});
  EXPECT_EQ(state(field).text(), "aQb");
  EXPECT_EQ(state(field).editor.caret(), 2U);
  EXPECT_EQ(changes, 1);
  EXPECT_FALSE(underline().has_value());
  EXPECT_EQ(window.cancelled, 0);
}

TEST_F(TextCompositionTest, CancelingLeavesTheTextAndTheSelection) {
  const flecs::entity field = makeField();
  edit(field, "hello");
  field.ensure<TextField>().editor.selectAll();
  step({CompositionEvent{"x", 1}});
  EXPECT_EQ(textFieldDisplayText(state(field)), "x");  // in place of the selection
  step({CompositionEvent{}});
  EXPECT_EQ(textFieldDisplayText(state(field)), "hello");
  EXPECT_EQ(state(field).editor.selectedText(), "hello");
  EXPECT_EQ(changes, 0);
}

TEST_F(TextCompositionTest, AcceptedTextReplacesTheSelection) {
  const flecs::entity field = makeField();
  edit(field, "hello");
  field.ensure<TextField>().editor.selectAll();
  step({CompositionEvent{"xy", 2}});
  step({CompositionEvent{}, TextEvent{U'x'}, TextEvent{U'y'}});
  EXPECT_EQ(state(field).text(), "xy");
}

TEST_F(TextCompositionTest, AcceptedTextIsOneUndoStep) {
  const flecs::entity field = makeField();
  edit(field, "ab");
  step({CompositionEvent{"xy", 2}});
  step({CompositionEvent{}, TextEvent{U'x'}, TextEvent{U'y'}});
  EXPECT_EQ(state(field).text(), "abxy");
  field.ensure<TextField>().editor.undo();
  EXPECT_EQ(state(field).text(), "ab");
}

TEST_F(TextCompositionTest, KeysDoNothingMeanwhileAndAPassedOnKeyFollowsTheText) {
  const flecs::entity field = makeField();
  edit(field, "ab");
  step({CompositionEvent{"x", 1}});
  step({KeyEvent{.key = Key::Enter}, KeyEvent{.key = Key::Backspace}});
  EXPECT_EQ(submits, 0);
  EXPECT_EQ(state(field).text(), "ab");
  EXPECT_EQ(state(field).composition, "x");
  step({CompositionEvent{}, TextEvent{U'x'}, KeyEvent{.key = Key::Enter}});
  EXPECT_EQ(state(field).text(), "abx");
  EXPECT_EQ(submits, 1);
}

TEST_F(TextCompositionTest, LeavingTheFieldKeepsWhatIsShown) {
  const flecs::entity field = makeField();
  const flecs::entity other = makeField();
  edit(field, "ab");
  step({CompositionEvent{"xy", 2}});
  step({KeyEvent{.key = Key::Tab}});
  EXPECT_TRUE(other.has<Focused>());
  EXPECT_EQ(state(field).text(), "abxy");
  EXPECT_EQ(state(other).text(), "");
  EXPECT_EQ(changes, 1);
  EXPECT_EQ(window.cancelled, 1);  // once: the input method starts anew
  step();
  EXPECT_EQ(window.cancelled, 1);
}

TEST_F(TextCompositionTest, APressInATurnedFieldKeepsWhatIsShownAndPlacesTheCaret) {
  const flecs::entity field = makeField();
  box.ensure<Transform2D>().rotation = 0.6F;
  edit(field, "ab");
  step({CompositionEvent{"xyz", 3}});
  // On the boundary between "abx" and "yz", as drawn.
  const glm::vec4 caret = *textFieldCaretRect(state(field), field.get<LayoutRect>().size);
  const float back = caretX(*font, "abxyz", state(field).size, 5) - caretX(*font, "abxyz", state(field).size, 3);
  const glm::vec2 at = transformPoint(field.get<WorldTransform2D>().matrix, {caret.x - back, caret.y + (caret.w * 0.5F)});
  step({}, {.position = at, .primaryDown = true});
  EXPECT_EQ(state(field).text(), "abxyz");
  EXPECT_EQ(state(field).editor.caret(), 3U);
  EXPECT_EQ(changes, 1);
  EXPECT_EQ(window.cancelled, 1);
}

TEST_F(TextCompositionTest, WrapsInMultilineFieldsAndUnderlinesEveryLine) {
  const flecs::entity field = makeField({.multiline = true, .rows = 4});
  edit(field, "");
  step({CompositionEvent{"some words to wrap over lines", 29}});
  step();
  const std::size_t lines = state(field).lines.size();
  EXPECT_GT(lines, 1U);
  EXPECT_EQ(std::ranges::count_if(boxes, [](const Box& b) { return b.size.y < 2.0F && b.size.x > 2.0F; }),
            static_cast<std::ptrdiff_t>(lines));
}

TEST_F(TextCompositionTest, TextShortenedAfterTheFieldsUpdateIsNoTrouble) {
  const flecs::entity field = makeField({.multiline = true, .rows = 4});
  edit(field, "some words to wrap over lines");
  field.observe<TextSubmitted>([](flecs::entity self) {
    afterEvents(self.world(), [self] {
      self.ensure<TextField>().editor.setText("");
      self.modified<TextField>();
    });
  });
  step({KeyEvent{.key = Key::Enter, .modifiers = {.control = true}}});
  EXPECT_EQ(submits, 1);
  EXPECT_EQ(state(field).text(), "");
  step();
  EXPECT_EQ(state(field).lines.size(), 1U);
}

TEST_F(TextCompositionTest, LimitsAndFiltersApplyToWhatIsAccepted) {
  const flecs::entity field = makeField({.maxLength = 3, .accepts = [](char32_t c) { return c != U'x'; }});
  const flecs::entity other = makeField();
  edit(field, "ab");
  step({CompositionEvent{"xyz", 3}});
  EXPECT_EQ(textFieldDisplayText(state(field)), "abxyz");
  ui.focus().focus(other);
  step();
  EXPECT_EQ(state(field).text(), "aby");
}

TEST_F(TextCompositionTest, InputMethodsAreOnWhileAFieldHasFocusButNotForPasswords) {
  const flecs::entity field = makeField();
  const flecs::entity password = makeField({.password = true});
  window.textInput = TextInputArea{};
  step();
  EXPECT_FALSE(window.textInput.has_value());  // off from the start
  ui.focus().focus(field);
  step();
  EXPECT_TRUE(window.textInput.has_value());
  ui.focus().focus(password);
  step();
  EXPECT_FALSE(window.textInput.has_value());
  step({CompositionEvent{"ab", 2}});  // from a system that has no off
  EXPECT_EQ(state(password).composition, "");
  EXPECT_EQ(window.cancelled, 1);
}

TEST_F(TextCompositionTest, TheWindowKnowsTheCaretsPlaceInTurnedAndScrolledFields) {
  const flecs::entity field = makeField();
  edit(field, "ab");
  const auto expected = [&] {
    const glm::vec4 caret = *textFieldCaretRect(state(field), field.get<LayoutRect>().size);
    return transformedBounds(field.get<WorldTransform2D>().matrix, glm::vec2{caret}, {caret.x + caret.z, caret.y + caret.w});
  };
  ASSERT_TRUE(window.textInput.has_value());
  const float x = 100 + state(field).padding.x + caretX(*font, "ab", state(field).size, 2);
  EXPECT_NEAR(window.textInput->position.x, x, 0.01F);
  EXPECT_EQ(window.textInput->position, expected().min);

  box.ensure<Transform2D>().rotation = 1.2F;
  step();
  step();
  EXPECT_NEAR(window.textInput->position.x, expected().min.x, 0.01F);
  EXPECT_NEAR(window.textInput->position.y, expected().min.y, 0.01F);
  EXPECT_GT(window.textInput->size.x, 5.0F);  // a turned caret is wider

  // Text wider than the field scrolls: the caret stays inside.
  box.ensure<Transform2D>().rotation = 0.0F;
  step({CompositionEvent{"a rather long text for such a narrow field", 42}});
  step();
  EXPECT_GT(state(field).scroll.x, 0.0F);
  EXPECT_LE(window.textInput->position.x, 220.0F);
  EXPECT_GE(window.textInput->position.x, 200.0F);
}

}  // namespace
