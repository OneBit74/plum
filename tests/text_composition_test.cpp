// SPDX-License-Identifier: MPL-2.0
// Text composed by an input method: what windows report (UTF-16, keys the input method
// used), and what a text field does with it: shown at the caret, in the text once accepted.
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "plum/ecs/after_events.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "text_field_parts.hpp"
#include "fake_windows.hpp"
#include "text_input.hpp"
#include "ui_fixture.hpp"
#include "xim_preedit.hpp"
#include "test_paths.hpp"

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

TEST(TextInputTest, TheClauseBeingConvertedIsInBytesToo) {
  EXPECT_EQ(detail::compositionEvent(u"\u304B\u306Ax", 2, {1, 2}),
            (CompositionEvent{.text = "\xE3\x81\x8B\xE3\x81\xAAx", .caret = 6, .clauseStart = 3, .clauseEnd = 6}));
  EXPECT_EQ(detail::compositionEvent(u"ab", 1, {1, 9}),
            (CompositionEvent{.text = "ab", .caret = 1, .clauseStart = 1, .clauseEnd = 2}));
  EXPECT_EQ(detail::compositionEvent(u"ab", 1, {1, 1}), (CompositionEvent{"ab", 1}));  // empty: none
  // Windows' attributes: input 0, target converted 1, converted 2, target not converted 3.
  using namespace std::string_view_literals;
  const auto clause = [](std::string_view attributes) {
    const detail::Utf16Range range = detail::targetClause(attributes);
    return std::pair{range.start, range.end};
  };
  EXPECT_EQ(clause("\2\2\1\1\1\2"sv), (std::pair<std::size_t, std::size_t>{2, 5}));
  EXPECT_EQ(clause("\3\3"sv), (std::pair<std::size_t, std::size_t>{0, 2}));
  const auto [start, end] = clause("\0\0"sv);
  EXPECT_EQ(start, end);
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

// What X11's input methods tell: changes of a text kept here, counted in characters.
class XimPreeditTest : public ::testing::Test {
 protected:
  using Feedback = detail::XimPreedit::Feedback;
  static constexpr Feedback kPlain = 2;  // XIMUnderline
  static constexpr Feedback kTarget = detail::XimPreedit::kReverse;

  void draw(int first, int removed, std::u32string_view text, int caret, const std::vector<Feedback>& feedback = {}) {
    preedit.draw(first, removed, text, feedback, caret, events);
  }
  std::vector<InputEvent> take() { return std::exchange(events, {}); }

  detail::XimPreedit preedit;
  std::vector<InputEvent> events;
};

TEST_F(XimPreeditTest, ChangesAreCountedInCharactersAndReportedInBytes) {
  preedit.clear(events);
  EXPECT_TRUE(events.empty());  // it starts: nothing to show yet
  draw(0, 0, U"a\u304B\U00020BB7", 2);
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{"a\xE3\x81\x8B\xF0\xA0\xAE\xB7", 4}}));
  draw(1, 1, U"\u00E9x", 4);  // in the middle: one character gives way to two
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{"a\xC3\xA9x\xF0\xA0\xAE\xB7", 8}}));
  draw(1, 2, {}, 1);  // a deletion
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{"a\xF0\xA0\xAE\xB7", 1}}));
  draw(1, 0, {}, 1);  // no change: no event
  EXPECT_TRUE(events.empty());
  draw(0, 2, {}, 0);
  preedit.clear(events);  // over
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{}}));
}

TEST_F(XimPreeditTest, PositionsOutsideTheTextAreMovedIntoIt) {
  draw(5, 9, U"ab", 7);
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{"ab", 2}}));
  draw(-1, -3, U"c", -2);
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{"cab", 0}}));
  draw(1, 99, U"", 1);
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{"c", 1}}));
  draw(0, 1, std::u32string{static_cast<char32_t>(0xD800)}, 1);  // no character
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{"\xEF\xBF\xBD", 3}}));
}

TEST_F(XimPreeditTest, TheFeedbackTellsTheClauseBeingConverted) {
  draw(0, 0, U"\u304B\u306Ab", 0, {kPlain, kTarget, kTarget});
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{.text = "\xE3\x81\x8B\xE3\x81\xAA"
                                                                      "b",
                                                              .caret = 0,
                                                              .clauseStart = 3,
                                                              .clauseEnd = 7}}));
  const std::vector<Feedback> firstOnly{detail::XimPreedit::kHighlight | kPlain, kPlain, kPlain, kTarget};
  preedit.mark(0, firstOnly, 1, events);  // the text stays; one too many is left out
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{.text = "\xE3\x81\x8B\xE3\x81\xAA"
                                                                      "b",
                                                              .caret = 3,
                                                              .clauseStart = 0,
                                                              .clauseEnd = 3}}));
  draw(0, 1, U"xy", 2, {kTarget});  // less feedback than text: the rest is plain
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{.text = "xy\xE3\x81\xAA"
                                                                      "b",
                                                              .caret = 2,
                                                              .clauseStart = 0,
                                                              .clauseEnd = 1}}));
}

TEST_F(XimPreeditTest, TheCaretMovesOnItsOwn) {
  draw(0, 0, U"\u304Bab", 3);
  take();
  constexpr int kForward = 0;
  constexpr int kBackward = 1;
  constexpr int kUp = 4;
  constexpr int kLineStart = 8;
  constexpr int kLineEnd = 9;
  constexpr int kAbsolute = 10;
  EXPECT_EQ(preedit.moveCaret(kForward, 0, events), 3);  // at the end already
  EXPECT_EQ(preedit.moveCaret(kUp, 0, events), 3);       // one line
  EXPECT_TRUE(events.empty());
  EXPECT_EQ(preedit.moveCaret(kAbsolute, 1, events), 1);
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{"\xE3\x81\x8B"
                                                              "ab",
                                                              3}}));
  EXPECT_EQ(preedit.moveCaret(kBackward, 0, events), 0);
  EXPECT_EQ(preedit.moveCaret(kBackward, 0, events), 0);
  EXPECT_EQ(preedit.moveCaret(kLineEnd, 0, events), 3);
  EXPECT_EQ(preedit.moveCaret(kLineStart, 0, events), 0);
  EXPECT_EQ(preedit.moveCaret(kForward, 0, events), 1);
}

TEST_F(XimPreeditTest, AcceptedTextEndsTheCompositionFirst) {
  EXPECT_TRUE(preedit.accept(U"a", events));  // nothing composed
  EXPECT_TRUE(events.empty());
  draw(0, 0, U"ab", 2);
  take();
  EXPECT_TRUE(preedit.accept(U"a", events));
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{}}));
  draw(0, 2, U"b", 1);  // the input method goes on with the rest
  EXPECT_EQ(take(), (std::vector<InputEvent>{CompositionEvent{"b", 1}}));
}

TEST_F(XimPreeditTest, WhatWasCancelledIsNotAcceptedAfterAll) {
  draw(0, 0, U"ab", 2);
  take();
  preedit.cancel();
  EXPECT_FALSE(preedit.composing());
  EXPECT_FALSE(preedit.accept(U"ab", events));
  EXPECT_TRUE(preedit.accept(U"ab", events));  // once
  draw(0, 2, {}, 0);                           // the input method clears it late
  preedit.clear(events);
  EXPECT_TRUE(events.empty());
  // Other text, or a new composition, is accepted.
  draw(0, 0, U"x", 1);
  preedit.cancel();
  EXPECT_TRUE(preedit.accept(U"y", events));
  draw(0, 0, U"x", 1);
  preedit.cancel();
  draw(0, 0, U"x", 1);
  EXPECT_TRUE(preedit.accept(U"x", events));
}

class TextCompositionTest : public testing_support::UiFixture {
 protected:
  TextCompositionTest() {
    font = std::make_shared<SlugFont>(FontFace{plum::testing_support::testAssets() / "fonts/Inter-Regular.ttf"},
                                      U"abcdefghijklmnopqrstuvwxyz ");
    ON_CALL(renderer, font(_)).WillByDefault([this](FontId) { return font; });
    ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(1.0F));
    ON_CALL(renderer, drawText(_)).WillByDefault([this](const Text& text) { drawn.emplace_back(text.utf8); });
    ON_CALL(renderer, drawBox(_)).WillByDefault([this](const Box& drawnBox) { boxes.push_back(drawnBox); });
    setShortcutStyle(world, ShortcutStyle::Standard);
  }

  flecs::entity makeField(TextField field = {.textSize = 16}) {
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
    e.ensure<TextField>().text = std::move(text);
    step();
  }
  // The underline of a composition: the only flat box drawn.
  [[nodiscard]] std::optional<Box> underline() const {
    const auto found = std::ranges::find_if(boxes, [](const Box& b) { return b.size.y < 2.0F && b.size.x > 2.0F; });
    return found != boxes.end() ? std::optional{*found} : std::nullopt;
  }
  static const TextFieldState& state(flecs::entity e) { return e.get<TextFieldState>(); }
  static const std::string& text(flecs::entity e) { return e.get<TextField>().text; }
  static detail::FieldView view(flecs::entity e) { return *detail::viewField(e); }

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
  field.ensure<TextFieldState>().editor.moveTo(1, false);
  step({CompositionEvent{"xyz", 2}});
  EXPECT_EQ(text(field), "ab");
  EXPECT_EQ(changes, 0);
  EXPECT_EQ(detail::textFieldDisplayText(view(field)), "axyzb");
  EXPECT_EQ(detail::textFieldShownCaret(view(field)), 3U);
  EXPECT_EQ(detail::textFieldToDisplay(view(field), 2), 5U);    // after the b
  EXPECT_EQ(detail::textFieldFromDisplay(view(field), 2), 1U);  // inside: where it was started
  EXPECT_EQ(detail::textFieldFromDisplay(view(field), 5), 2U);
  EXPECT_TRUE(std::ranges::contains(drawn, std::string{"axyzb"}));
  ASSERT_TRUE(underline().has_value());
  EXPECT_NEAR(underline()->size.x, caretX(*font, "axyzb", field.get<TextField>().textSize, 4) - caretX(*font, "axyzb", field.get<TextField>().textSize, 1), 0.01F);

  step({CompositionEvent{}, TextEvent{U'Q'}});
  EXPECT_EQ(text(field), "aQb");
  EXPECT_EQ(state(field).editor.caret(), 2U);
  EXPECT_EQ(changes, 1);
  EXPECT_FALSE(underline().has_value());
  EXPECT_EQ(window.cancelled, 0);
}

TEST_F(TextCompositionTest, CancelingLeavesTheTextAndTheSelection) {
  const flecs::entity field = makeField();
  edit(field, "hello");
  field.ensure<TextFieldState>().editor.selectAll();
  step({CompositionEvent{"x", 1}});
  EXPECT_EQ(detail::textFieldDisplayText(view(field)), "x");  // in place of the selection
  step({CompositionEvent{}});
  EXPECT_EQ(detail::textFieldDisplayText(view(field)), "hello");
  EXPECT_EQ(state(field).editor.selectedText(), "hello");
  EXPECT_EQ(changes, 0);
}

TEST_F(TextCompositionTest, AcceptedTextReplacesTheSelection) {
  const flecs::entity field = makeField();
  edit(field, "hello");
  field.ensure<TextFieldState>().editor.selectAll();
  step({CompositionEvent{"xy", 2}});
  step({CompositionEvent{}, TextEvent{U'x'}, TextEvent{U'y'}});
  EXPECT_EQ(text(field), "xy");
}

TEST_F(TextCompositionTest, AcceptedTextIsOneUndoStep) {
  const flecs::entity field = makeField();
  edit(field, "ab");
  step({CompositionEvent{"xy", 2}});
  step({CompositionEvent{}, TextEvent{U'x'}, TextEvent{U'y'}});
  EXPECT_EQ(text(field), "abxy");
  field.ensure<TextFieldState>().editor.undo();
  step();
  EXPECT_EQ(text(field), "ab");
}

TEST_F(TextCompositionTest, KeysDoNothingMeanwhileAndAPassedOnKeyFollowsTheText) {
  const flecs::entity field = makeField();
  edit(field, "ab");
  step({CompositionEvent{"x", 1}});
  step({KeyEvent{.key = Key::Enter}, KeyEvent{.key = Key::Backspace}});
  EXPECT_EQ(submits, 0);
  EXPECT_EQ(text(field), "ab");
  EXPECT_EQ(state(field).composition, "x");
  step({CompositionEvent{}, TextEvent{U'x'}, KeyEvent{.key = Key::Enter}});
  EXPECT_EQ(text(field), "abx");
  EXPECT_EQ(submits, 1);
}

TEST_F(TextCompositionTest, LeavingTheFieldKeepsWhatIsShown) {
  const flecs::entity field = makeField();
  const flecs::entity other = makeField();
  edit(field, "ab");
  step({CompositionEvent{"xy", 2}});
  step({KeyEvent{.key = Key::Tab}});
  EXPECT_TRUE(other.has<Focused>());
  EXPECT_EQ(text(field), "abxy");
  EXPECT_EQ(text(other), "");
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
  const glm::vec4 caret = *detail::textFieldCaretRect(view(field), field.get<LayoutRect>().size);
  const float back = caretX(*font, "abxyz", field.get<TextField>().textSize, 5) - caretX(*font, "abxyz", field.get<TextField>().textSize, 3);
  const glm::vec2 at = transformPoint(field.get<WorldTransform2D>().matrix, {caret.x - back, caret.y + (caret.w * 0.5F)});
  step({}, {.position = at, .primaryDown = true});
  EXPECT_EQ(text(field), "abxyz");
  EXPECT_EQ(state(field).editor.caret(), 3U);
  EXPECT_EQ(changes, 1);
  EXPECT_EQ(window.cancelled, 1);
}

TEST_F(TextCompositionTest, AFieldWithoutATextSizeHasTheThemes) {
  const flecs::entity field = makeField({});
  const flecs::entity own = makeField({.textSize = 15});
  step();
  const float before = field.get<LayoutRect>().size.y;
  EXPECT_EQ(before, own.get<LayoutRect>().size.y);
  Theme theme = themeOf(world);
  ASSERT_EQ(theme.textSize, 15.0F);
  theme.textSize = 30;
  world.set<Theme>(theme);
  step();
  EXPECT_GT(field.get<LayoutRect>().size.y, before + 10);
  EXPECT_EQ(own.get<LayoutRect>().size.y, before);
}

TEST_F(TextCompositionTest, TheClauseBeingConvertedIsUnderlinedThicker) {
  const flecs::entity field = makeField({.textSize = 14});
  edit(field, "ab");
  field.ensure<TextFieldState>().editor.moveTo(1, false);
  step({CompositionEvent{.text = "vwxyz", .caret = 4, .clauseStart = 1, .clauseEnd = 4}});
  const auto lines = [&] {
    std::vector<Box> flat;
    std::ranges::copy_if(boxes, std::back_inserter(flat), [](const Box& b) { return b.size.y < 5.0F && b.size.x > 2.0F; });
    return flat;
  };
  const std::vector<Box> marked = lines();
  ASSERT_EQ(marked.size(), 3U);  // before it, the clause, behind it
  EXPECT_FLOAT_EQ(marked[0].size.y, 1.0F);
  EXPECT_FLOAT_EQ(marked[1].size.y, 2.0F);
  EXPECT_FLOAT_EQ(marked[2].size.y, 1.0F);
  const auto x = [&](std::size_t offset) { return caretX(*font, "avwxyzb", 14, offset); };
  EXPECT_NEAR(marked[1].size.x, x(5) - x(2), 0.01F);
  for (std::size_t i = 0; i + 1 < marked.size(); ++i) {  // side by side, with the same upper edge
    EXPECT_NEAR(marked[i].center.x + (marked[i].size.x * 0.5F), marked[i + 1].center.x - (marked[i + 1].size.x * 0.5F), 0.01F);
    EXPECT_NEAR(marked[i].center.y - (marked[i].size.y * 0.5F), marked[i + 1].center.y - (marked[i + 1].size.y * 0.5F), 0.01F);
  }
  // Another clause; then none, and past the text's end.
  step({CompositionEvent{.text = "vwxyz", .caret = 5, .clauseStart = 4, .clauseEnd = 99}});
  ASSERT_EQ(lines().size(), 2U);
  EXPECT_FLOAT_EQ(lines()[1].size.y, 2.0F);
  step({CompositionEvent{"vwxyz", 5}});
  ASSERT_EQ(lines().size(), 1U);
  EXPECT_FLOAT_EQ(lines()[0].size.y, 1.0F);
  step({CompositionEvent{.text = "vw", .caret = 2, .clauseStart = 0, .clauseEnd = 2}});
  step({CompositionEvent{}});
  EXPECT_TRUE(lines().empty());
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
      self.ensure<TextField>().text = "";
      self.modified<TextField>();
    });
  });
  step({KeyEvent{.key = Key::Enter, .modifiers = {.control = true}}});
  EXPECT_EQ(submits, 1);
  EXPECT_EQ(text(field), "");
  step();
  EXPECT_EQ(state(field).lines.size(), 1U);
}

TEST_F(TextCompositionTest, LimitsAndFiltersApplyToWhatIsAccepted) {
  const flecs::entity field = makeField({.maxLength = 3, .accepts = [](char32_t c) { return c != U'x'; }});
  const flecs::entity other = makeField();
  edit(field, "ab");
  step({CompositionEvent{"xyz", 3}});
  EXPECT_EQ(detail::textFieldDisplayText(view(field)), "abxyz");
  ui.focus().focus(other);
  step();
  EXPECT_EQ(text(field), "aby");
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

TEST_F(TextCompositionTest, AFingerThatOpenedAMenuOpensNoKeyboard) {
  const flecs::entity field = makeField();
  field.observe<ContextRequested>([](ContextRequested& request) { request.handled = true; });
  step();
  const std::shared_ptr<const TextInputPicker> pick = window.picker.lock();
  const PointerState held{.position = center(field), .primaryDown = true, .inside = true, .touch = true};
  for (const double seconds : {1.0, 1.2, 1.4}) {
    ui.update(root, {.pointer = held, .seconds = seconds, .window = &window}, renderer);
  }
  EXPECT_EQ((*pick)(center(field)), TextInputKind::None);
  ui.update(root, {.pointer = {.position = center(field), .inside = true, .touch = true}, .seconds = 1.5, .window = &window}, renderer);
  EXPECT_EQ((*pick)(center(field)), TextInputKind::Text);
}

// For a keyboard on the screen.
TEST_F(TextCompositionTest, TheWindowHearsOfPasswordFieldsApartFromTheOthers) {
  const flecs::entity field = makeField();
  const flecs::entity password = makeField({.password = true});
  step();
  EXPECT_FALSE(window.passwordInput.has_value());
  ui.focus().focus(password);
  step();
  ASSERT_TRUE(window.passwordInput.has_value());
  EXPECT_NEAR(window.passwordInput->position.y, center(password).y, 15.0F);  // the caret, in the second field
  ui.focus().focus(field);
  step();
  EXPECT_FALSE(window.passwordInput.has_value());
  EXPECT_TRUE(window.textInput.has_value());
  ui.focus().focus(password);
  step();
  ui.focus().focus({});
  step();
  EXPECT_FALSE(window.passwordInput.has_value());
}

TEST_F(TextCompositionTest, TheWindowCanAskWhereATapOpensTheKeyboard) {
  const flecs::entity field = makeField();
  const flecs::entity password = makeField({.password = true});
  const flecs::entity readOnly = makeField({.readOnly = true});
  box.ensure<Transform2D>().rotation = glm::radians(90.0F);
  step();
  const std::shared_ptr<const TextInputPicker> pick = window.picker.lock();
  ASSERT_NE(pick, nullptr);
  EXPECT_EQ((*pick)(center(field)), TextInputKind::Text);
  EXPECT_EQ((*pick)(center(password)), TextInputKind::Password);
  EXPECT_EQ((*pick)(center(readOnly)), TextInputKind::None);
  // Inside the turned field's upright bounds, or where it was before.
  EXPECT_EQ((*pick)({110, 105}), TextInputKind::None);
  EXPECT_EQ((*pick)(center(field) + glm::vec2(20, 0)), TextInputKind::None);
  // Something in front has the tap; if it leaves the focus where it is, too.
  const flecs::entity cover = spawn(root, Transform2D{.position = center(field)}, BoxVisual{.size = {20, 20}}, Interactive{}, DrawOrder{.z = 9});
  step();
  EXPECT_EQ((*pick)(center(field)), TextInputKind::None);
  cover.destruct();
  field.add<KeepsFocus>();
  step();
  EXPECT_EQ((*pick)(center(field)), TextInputKind::None);
}

TEST_F(TextCompositionTest, TheWindowKnowsTheCaretsPlaceInTurnedAndScrolledFields) {
  const flecs::entity field = makeField();
  edit(field, "ab");
  const auto expected = [&] {
    const glm::vec4 caret = *detail::textFieldCaretRect(view(field), field.get<LayoutRect>().size);
    return transformedBounds(field.get<WorldTransform2D>().matrix, glm::vec2{caret}, {caret.x + caret.z, caret.y + caret.w});
  };
  ASSERT_TRUE(window.textInput.has_value());
  const float x = 100 + field.get<TextField>().padding.x + caretX(*font, "ab", field.get<TextField>().textSize, 2);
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
