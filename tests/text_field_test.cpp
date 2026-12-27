// SPDX-License-Identifier: MPL-2.0
#include <gtest/gtest.h>

#include <algorithm>

#include <memory>
#include <string>
#include <vector>

#include "plum/render/affine2d.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/text/text_layout.hpp"
#include "text_field_parts.hpp"
#include "fake_windows.hpp"
#include "mocks.hpp"

namespace {

using plum::Key;
using plum::KeyAction;
using plum::KeyEvent;
using plum::LayoutItem;
using plum::SizeRule;
using plum::TextEvent;
using plum::TextField;
using ::testing::_;
using ::testing::NiceMock;

using plum::testing_support::FakeClipboard;

KeyEvent key(Key k, bool control = false, bool shift = false) {
  return {k, KeyAction::Press, {.shift = shift, .control = control}};
}

KeyEvent withMods(Key k, plum::KeyModifiers modifiers) { return {k, KeyAction::Press, modifiers}; }
constexpr plum::KeyModifiers kCmd{.super = true};
constexpr plum::KeyModifiers kCmdShift{.shift = true, .super = true};
constexpr plum::KeyModifiers kOption{.alt = true};
constexpr plum::KeyModifiers kOptionShift{.shift = true, .alt = true};

class TextFieldTest : public ::testing::Test {
 protected:
  void SetUp() override {
    plum::registerSceneComponents(world);
    plum::registerInteractionComponents(world);
    plum::registerFocusComponents(world);
    plum::registerLayoutComponents(world);
    plum::registerTextFieldComponents(world, &clipboard);
    // Ctrl conventions whatever the host (the Mac ones have their own tests below).
    plum::setShortcutStyle(world, plum::ShortcutStyle::Standard);
    const std::u32string glyphs = U"abcdefghijklmnopqrstuvwxyz ,.";
    font = std::make_shared<plum::SlugFont>(
        plum::FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts/Inter-Regular.ttf"},
        glyphs);
    ON_CALL(renderer, font(_)).WillByDefault([this](plum::FontId) { return font; });

    root = world.entity()
               .set<plum::Transform2D>({.position = {100, 100}})
               .set<plum::LayoutContainer>({});
    field = world.entity()
                .child_of(root)
                .set<plum::Transform2D>({})
                .set<LayoutItem>({SizeRule::fixed(120), SizeRule::fit()})
                .set<TextField>({.textSize = 16, .placeholder = "name"});
    field.observe<plum::TextChanged>([this] { ++changes; });
    field.observe<plum::TextSubmitted>([this] { ++submits; });
  }

  // One frame: layout, transforms, pointer, focus (with events), text fields.
  void frame(std::vector<plum::InputEvent> events = {}, glm::vec2 at = {0, 0}, bool down = false) {
    plum::updateLayout(root, {500, 500}, renderer);
    plum::updateWorldTransforms(root);
    const plum::PointerState pointer{.position = at, .primaryDown = down, .inside = true};
    interaction.update(root, pointer);
    focus.update(root, events, &interaction);
    plum::updateTextFields(world, interaction, pointer, time, renderer);
    time += 0.1F;
  }

  void type(std::u32string_view text) {
    std::vector<plum::InputEvent> events;
    for (const char32_t c : text) {
      events.emplace_back(TextEvent{c});
    }
    frame(events);
  }

  const plum::TextFieldState& state() { return field.get<plum::TextFieldState>(); }
  const std::string& text() { return field.get<TextField>().text; }
  plum::detail::FieldView view() { return *plum::detail::viewField(field); }

  flecs::world world;
  NiceMock<plum::testing_support::MockRenderer> renderer;
  std::shared_ptr<plum::SlugFont> font;
  FakeClipboard clipboard;
  plum::PointerInteraction interaction;
  plum::FocusManager focus;
  flecs::entity root;
  flecs::entity field;
  float time{0.0F};
  int changes{0};
  int submits{0};
};

TEST_F(TextFieldTest, GetsAThemedBackgroundUnlessItHasABox) {
  // The fixture's field has no box: it got the theme's field background.
  ASSERT_TRUE(field.has<plum::BoxVisual>());
  EXPECT_EQ(field.get<plum::Themed>().box, plum::ThemeColor::Field);
  EXPECT_EQ(field.get<plum::Themed>().radius, plum::ThemeRadius::Control);
  // A box (and theme roles) of its own are kept.
  const flecs::entity own = world.entity()
                                .child_of(root)
                                .set<plum::BoxVisual>({.color = {1, 0, 0, 1}})
                                .set<plum::Themed>({.text = plum::ThemeColor::Accent})
                                .set<TextField>({});
  EXPECT_EQ(own.get<plum::BoxVisual>().color, glm::vec4(1, 0, 0, 1));
  EXPECT_FALSE(own.get<plum::Themed>().box.has_value());
  EXPECT_EQ(own.get<plum::Themed>().text, plum::ThemeColor::Accent);
}

TEST_F(TextFieldTest, IsFocusableAndTakesTypedText) {
  EXPECT_TRUE(field.has<plum::Focusable>());
  EXPECT_TRUE(field.has<plum::AcceptsText>());
  frame({key(Key::Tab)});
  type(U"hello");
  EXPECT_EQ(text(), "hello");
  EXPECT_EQ(changes, 5);
}

TEST_F(TextFieldTest, TypedCharactersGetTheirGlyphsBuilt) {
  frame({key(Key::Tab)});
  const std::uint32_t enye =
      plum::FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts/Inter-Regular.ttf"}.glyphIndex(U'\u00F1');
  ASSERT_EQ(font->data().findGlyph(enye), nullptr);
  type(U"\u00F1");
  EXPECT_NE(font->data().findGlyph(enye), nullptr);
}

TEST_F(TextFieldTest, RightToLeftTextStartsAtTheRightEdge) {
  font->setFallbacks({std::make_shared<plum::SlugFont>(
      plum::FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts/NotoSansHebrew-Regular.ttf"})});
  frame({key(Key::Tab)});
  type(U"\u05E9\u05DC\u05D5\u05DD");  // shalom
  frame();
  const float inner = 120.0F - 16.0F;
  const float width = font->shape(text())->width * 16.0F;
  EXPECT_NEAR(plum::detail::textFieldLineStart(view(), text()), inner - width, 1e-3F);
  // A click just inside the right edge puts the caret before the first letter (offset 0).
  frame({}, {100.0F + 8.0F + inner - 1.0F, 110.0F}, /*down=*/true);
  frame({}, {100.0F + 8.0F + inner - 1.0F, 110.0F}, /*down=*/false);
  EXPECT_EQ(state().editor.caret(), 0U);

  // A space typed after the word stands left of it: the word stays at the right edge.
  frame({key(Key::End)});
  type(U" ");
  frame();
  const float both = font->shape(text())->width * 16.0F;
  EXPECT_GT(both, width);
  EXPECT_NEAR(plum::detail::textFieldLineStart(view(), text()), inner - both, 1e-3F);
}

TEST_F(TextFieldTest, ItsDirectionCanBeGiven) {
  field.ensure<TextField>().direction = plum::TextDirection::RightToLeft;
  frame({key(Key::Tab)});
  frame();
  const float inner = 120.0F - 16.0F;
  const plum::LineOrder order{plum::TextDirection::RightToLeft};
  EXPECT_NEAR(plum::detail::textFieldLineStart(view(), "", order), inner, 1e-3F) << "empty: the caret stands right";
  type(U"12.");
  frame();
  const auto run = font->shape("12.", {}, {}, order);
  EXPECT_EQ(run->glyphs.front().cluster, 2U) << "the full stop at the end, on the left";
  // A click at the right edge is before the first character, one on the left behind the last.
  const float left = inner - (run->width * 16.0F);
  frame({}, {108.0F + inner - 1.0F, 110.0F}, /*down=*/true);
  frame({}, {108.0F + inner - 1.0F, 110.0F}, /*down=*/false);
  EXPECT_EQ(state().editor.caret(), run->offsetAt(run->width - (1.0F / 16.0F)));
  frame({}, {108.0F + left + 0.5F, 110.0F}, /*down=*/true);
  frame({}, {108.0F + left + 0.5F, 110.0F}, /*down=*/false);
  EXPECT_EQ(state().editor.caret(), 3U);
}

TEST_F(TextFieldTest, UnusedShortcutsAndEscapeBubbleButTypingDoesNot) {
  std::vector<std::string> atRoot;
  root.observe<plum::KeyInput>([&](plum::KeyInput& input) {
    atRoot.push_back(std::to_string(static_cast<int>(input.event.key)));
  });
  root.observe<plum::TextInput>([&](plum::TextInput&) { atRoot.emplace_back("text"); });
  frame({key(Key::Tab)});
  type(U"ab");
  frame({key(Key::Left), key(Key::A, /*control=*/true)});
  EXPECT_TRUE(atRoot.empty());  // the field used all of it
  frame({key(Key::S, /*control=*/true)});
  ASSERT_EQ(atRoot.size(), 1U);  // Ctrl+S: not the field's, a global shortcut can have it
  // Escape first collapses the selection (Ctrl+A above), then leaves the field.
  frame({key(Key::Escape)});
  EXPECT_TRUE(field.has<plum::Focused>());
  frame({key(Key::Escape)});
  EXPECT_FALSE(field.has<plum::Focused>());
}

TEST_F(TextFieldTest, ShiftClickExtendsTheSelection) {
  frame({key(Key::Tab)});
  type(U"abcdef");
  frame({key(Key::Home)});
  const float afterE = plum::caretX(*font, "abcdef", 16, 5);
  const glm::vec2 at{108.0F + afterE, 110.0F};
  plum::updateLayout(root, {500, 500}, renderer);
  plum::updateWorldTransforms(root);
  const plum::PointerState shiftDown{.position = at, .primaryDown = true, .inside = true,
                                       .modifiers = {.shift = true}};
  interaction.update(root, shiftDown);
  focus.update(root, {}, &interaction);
  plum::updateTextFields(world, interaction, shiftDown, time, renderer);
  EXPECT_EQ(state().editor.selectedText(), "abcde");
}

TEST_F(TextFieldTest, CtrlZUndoesAndCtrlYRedoes) {
  frame({key(Key::Tab)});
  type(U"hi there");
  const int before = changes;
  frame({key(Key::Z, /*control=*/true)});
  EXPECT_EQ(text(), "hi ");
  EXPECT_EQ(changes, before + 1);
  frame({key(Key::Y, /*control=*/true)});
  EXPECT_EQ(text(), "hi there");
  frame({key(Key::Z, true), key(Key::Z, true, /*shift=*/true)});  // Ctrl+Shift+Z redoes too
  EXPECT_EQ(text(), "hi there");
}

TEST_F(TextFieldTest, MaxLengthLimitsTyping) {
  field.ensure<TextField>().maxLength = 3;
  frame({key(Key::Tab)});
  type(U"abcdef");
  EXPECT_EQ(text(), "abc");
}

TEST_F(TextFieldTest, PasswordFieldsShowBulletsAndDoNotCopy) {
  field.ensure<TextField>().password = true;
  frame({key(Key::Tab)});
  type(U"s3cr\u00E9t");  // 6 characters, one of them 2 bytes
  std::vector<plum::Text> texts;
  EXPECT_CALL(renderer, drawText(_)).WillRepeatedly([&](const plum::Text& t) { texts.push_back(t); });
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(texts.size(), 1U);
  EXPECT_EQ(texts[0].utf8, "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2");
  clipboard.text = "unchanged";
  frame({key(Key::A, true), key(Key::C, true), key(Key::X, true)});
  EXPECT_EQ(clipboard.text, "unchanged");
  EXPECT_EQ(text(), "s3cr\xC3\xA9t");  // cut refused too
  // A click between the 4th and 5th bullet puts the caret before the e-acute (byte 4).
  const float bullet = plum::caretX(*font, "\xE2\x80\xA2", 16, 3);
  frame({key(Key::End)});
  frame({}, {108.0F + (4.0F * bullet) + 0.5F, 110.0F}, /*down=*/true);
  EXPECT_EQ(state().editor.caret(), 4U);
}

TEST_F(TextFieldTest, AFilterDropsCharactersItDoesNotAccept) {
  field.ensure<TextField>().accepts = plum::textFilters::digits;
  frame({key(Key::Tab)});
  type(U"a1b2");
  EXPECT_EQ(text(), "12");
  clipboard.text = "x3y";
  frame({key(Key::V, /*control=*/true)});
  EXPECT_EQ(text(), "123");
}

TEST_F(TextFieldTest, EditingKeysWork) {
  frame({key(Key::Tab)});
  type(U"hello world");
  frame({key(Key::Backspace, /*control=*/true)});
  EXPECT_EQ(text(), "hello ");
  frame({key(Key::Home), key(Key::Delete)});
  EXPECT_EQ(text(), "ello ");
  frame({key(Key::End), key(Key::Left, false, /*shift=*/true), key(Key::Left, false, true)});
  EXPECT_EQ(state().editor.selectedText(), "o ");
  type(U"!");
  EXPECT_EQ(text(), "ell!");
}

TEST_F(TextFieldTest, CopyCutAndPasteUseTheClipboard) {
  frame({key(Key::Tab)});
  type(U"abc def");
  frame({key(Key::A, /*control=*/true), key(Key::C, true)});
  EXPECT_EQ(clipboard.text, "abc def");
  frame({key(Key::Left, /*control=*/true, /*shift=*/true)});
  frame({key(Key::End), key(Key::Left, true, true), key(Key::X, true)});
  EXPECT_EQ(clipboard.text, "def");
  EXPECT_EQ(text(), "abc ");
  clipboard.text = "x\ny";
  frame({key(Key::V, true)});
  EXPECT_EQ(text(), "abc x y");  // single line: the break became a space
}

TEST_F(TextFieldTest, EnterSubmitsWithoutClicking) {
  int clicks = 0;
  field.observe<plum::Click>([&](plum::Click&) { ++clicks; });
  frame({key(Key::Tab), key(Key::Enter)});
  EXPECT_EQ(submits, 1);
  EXPECT_EQ(clicks, 0);
}

TEST_F(TextFieldTest, IgnoresInputWhenNotFocused) {
  type(U"zzz");
  EXPECT_EQ(text(), "");
  EXPECT_EQ(changes, 0);
}

TEST_F(TextFieldTest, SurvivesDeletionAndComponentRemoval) {
  frame({key(Key::Tab)});
  field.remove<TextField>();
  type(U"x");  // the field's observers must not re-add the component
  EXPECT_FALSE(field.has<TextField>());
  field.destruct();
  type(U"y");
  frame({key(Key::Tab)});
  SUCCEED();
}

TEST_F(TextFieldTest, ClickPlacesTheCaretAndDragSelects) {
  frame({key(Key::Tab)});
  type(U"abcdef");
  // Field origin is (100, 100); text starts after the 8 px padding.
  const float afterB = plum::caretX(*font, "abcdef", 16, 2);
  const float afterE = plum::caretX(*font, "abcdef", 16, 5);
  frame({}, {108 + afterB, 110}, /*down=*/true);
  EXPECT_EQ(state().editor.caret(), 2U);
  EXPECT_FALSE(state().editor.hasSelection());
  frame({}, {108 + afterE, 110}, true);  // drag
  EXPECT_EQ(state().editor.selectedText(), "cde");
  frame({}, {108 + afterE, 110}, false);
  EXPECT_FALSE(state().dragging);
}

// A field shrunk to nothing while its text is being selected (an animated panel closing):
// no point is in its coordinates, so the selection stays as it is.
TEST_F(TextFieldTest, ASelectionDragSurvivesScaleZero) {
  frame({key(Key::Tab)});
  type(U"abcdef");
  const float afterB = plum::caretX(*font, "abcdef", 16, 2);
  const float afterE = plum::caretX(*font, "abcdef", 16, 5);
  frame({}, {108 + afterB, 110}, /*down=*/true);
  frame({}, {108 + afterE, 110}, true);
  ASSERT_EQ(state().editor.selectedText(), "cde");
  root.ensure<plum::Transform2D>().scale = {0, 0};
  frame({}, {108 + afterE, 110}, true);
  EXPECT_EQ(state().editor.selectedText(), "cde");
  EXPECT_TRUE(state().dragging);
  root.ensure<plum::Transform2D>().scale = {1, 1};
  frame({}, {108 + afterE, 110}, true);
  EXPECT_EQ(state().editor.selectedText(), "cde");
}

TEST_F(TextFieldTest, DoubleClickSelectsAWord) {
  frame({key(Key::Tab)});
  type(U"ab cd");
  const float insideCd = plum::caretX(*font, "ab cd", 16, 4);
  frame({}, {108 + insideCd, 110}, true);
  frame({}, {108 + insideCd, 110}, false);
  frame({}, {108 + insideCd, 110}, true);  // within the double click time
  EXPECT_EQ(state().editor.selectedText(), "cd");
}

TEST_F(TextFieldTest, ScrollsToKeepTheCaretVisible) {
  frame({key(Key::Tab)});
  type(U"the quick brown fox jumps over the lazy dog");
  frame();
  const float inner = 120.0F - 16.0F;
  const float end = plum::caretX(*font, text(), 16, text().size());
  EXPECT_NEAR(state().scroll.x, end - inner + 1.0F, 0.01F);  // caret at the right edge
  frame({key(Key::Home)});
  EXPECT_EQ(state().scroll.x, 0.0F);
}

TEST_F(TextFieldTest, FitWidthComesFromThePlaceholderNotTheText) {
  field.set<LayoutItem>({SizeRule::fit(), SizeRule::fit()});
  frame({key(Key::Tab)});
  const float placeholder = plum::measureText(*font, "name", 16).width;
  EXPECT_NEAR(field.get<plum::LayoutRect>().size.x, placeholder + 1.0F + 16.0F, 0.01F);
  type(U"much longer than the placeholder");
  frame();
  EXPECT_NEAR(field.get<plum::LayoutRect>().size.x, placeholder + 1.0F + 16.0F, 0.01F);
}

// Typing at the end of a full, growing field used to widen the field each frame (its fit
// width followed the text) while the scroll was computed for last frame's width, so the
// text jittered. The field must keep its width and the scroll must settle.
TEST_F(TextFieldTest, TypingIntoAFullGrowingFieldKeepsItsSizeAndScrollStable) {
  const flecs::entity row = world.entity()
                                .child_of(root)
                                .set<plum::Transform2D>({})
                                .set<plum::LayoutContainer>({.direction = plum::LayoutDirection::Row})
                                .set<LayoutItem>({SizeRule::fixed(150), SizeRule::fit()});
  field.child_of(row).set<LayoutItem>({SizeRule::grow(), SizeRule::fit()});
  frame({key(Key::Tab)});
  for (const char32_t c : std::u32string_view{U"typing well past the right edge of the field"}) {
    type(std::u32string(1, c));
    EXPECT_FLOAT_EQ(field.get<plum::LayoutRect>().size.x, 150.0F);
  }
  frame();
  const float settled = state().scroll.x;
  frame();
  frame();
  EXPECT_FLOAT_EQ(state().scroll.x, settled);
  const float end = plum::caretX(*font, text(), 16, text().size());
  EXPECT_NEAR(settled, end - (150.0F - 16.0F) + 1.0F, 0.01F);
}

TEST_F(TextFieldTest, DrawsClippedTextSelectionAndCaret) {
  // Boxes besides the field's own (theme) background: selection, caret, focus ring.
  std::vector<plum::Box> boxes;
  std::vector<plum::Text> texts;
  int backgrounds = 0;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& b) {
    if (b.color == plum::themeOf(world)[plum::ThemeColor::Field]) {
      ++backgrounds;
    } else {
      boxes.push_back(b);
    }
  });
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const plum::Text& t) { texts.push_back(t); });

  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(texts.size(), 1U);
  EXPECT_EQ(texts[0].utf8, "name");  // placeholder while empty
  EXPECT_TRUE(boxes.empty());        // no caret without focus
  EXPECT_EQ(backgrounds, 1);         // the field's own background

  frame({key(Key::Tab)});
  type(U"abc");
  frame({key(Key::A, true)});
  texts.clear();
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(texts.size(), 1U);
  EXPECT_EQ(texts[0].utf8, "abc");
  ASSERT_TRUE(texts[0].clip.has_value());
  EXPECT_FLOAT_EQ(texts[0].clip->min.x, 108.0F);  // inside the left padding
  EXPECT_FLOAT_EQ(texts[0].clip->max.x, 212.0F);  // 100 + 120 - 8
  ASSERT_FALSE(boxes.empty());                     // selection (and maybe the caret)
  EXPECT_EQ(boxes[0].color, plum::themeOf(world)[plum::ThemeColor::Selection]);  // unset: the theme's
}

}  // namespace

namespace {

// --- Mac conventions (Cmd and Option) ---

TEST(ShortcutStyleTest, HostStyleAndModifierHelpers) {
#if defined(__APPLE__)
  EXPECT_EQ(plum::hostShortcutStyle(), plum::ShortcutStyle::Mac);
#else
  EXPECT_EQ(plum::hostShortcutStyle(), plum::ShortcutStyle::Standard);
#endif
  flecs::world world;
  plum::registerFocusComponents(world);
  EXPECT_EQ(plum::shortcutStyleOf(world), plum::hostShortcutStyle());  // unset: the host's
  plum::setShortcutStyle(world, plum::ShortcutStyle::Mac);
  EXPECT_EQ(plum::shortcutStyleOf(world), plum::ShortcutStyle::Mac);

  using plum::ShortcutStyle;
  EXPECT_TRUE(plum::primaryModifier(kCmd, ShortcutStyle::Mac));
  EXPECT_FALSE(plum::primaryModifier({.control = true}, ShortcutStyle::Mac));
  EXPECT_TRUE(plum::primaryModifier({.control = true}, ShortcutStyle::Standard));
  EXPECT_FALSE(plum::primaryModifier(kCmd, ShortcutStyle::Standard));
  EXPECT_TRUE(plum::wordModifier(kOption, ShortcutStyle::Mac));
  EXPECT_TRUE(plum::wordModifier({.control = true}, ShortcutStyle::Standard));
}

class MacTextFieldTest : public TextFieldTest {
 protected:
  void SetUp() override {
    TextFieldTest::SetUp();
    plum::setShortcutStyle(world, plum::ShortcutStyle::Mac);
    frame({key(Key::Tab)});
  }
};

TEST_F(MacTextFieldTest, CmdDrivesClipboardSelectAllAndUndo) {
  type(U"hello world");
  frame({withMods(Key::A, kCmd), withMods(Key::C, kCmd)});
  EXPECT_EQ(clipboard.text, "hello world");
  frame({withMods(Key::X, kCmd)});
  EXPECT_EQ(text(), "");
  frame({withMods(Key::V, kCmd), withMods(Key::V, kCmd)});
  EXPECT_EQ(text(), "hello worldhello world");
  frame({withMods(Key::Z, kCmd)});
  EXPECT_EQ(text(), "hello world");
  frame({withMods(Key::Z, kCmdShift)});  // Cmd+Shift+Z redoes
  EXPECT_EQ(text(), "hello worldhello world");
  // Ctrl+B is no command on a Mac: it bubbles on.
  int atRoot = 0;
  root.observe<plum::KeyInput>([&](plum::KeyInput&) { ++atRoot; });
  frame({key(Key::B, /*control=*/true)});
  EXPECT_EQ(atRoot, 1);
}

TEST_F(MacTextFieldTest, OptionMovesAndDeletesByWordCmdByLine) {
  type(U"one two three");
  frame({withMods(Key::Left, kOption)});
  EXPECT_EQ(state().editor.caret(), 8U);  // before "three"
  frame({withMods(Key::Left, kOptionShift)});
  EXPECT_EQ(state().editor.selectedText(), "two ");
  frame({withMods(Key::Left, kCmd)});
  EXPECT_EQ(state().editor.caret(), 0U);
  frame({withMods(Key::Right, kCmdShift)});
  EXPECT_EQ(state().editor.selectedText(), "one two three");
  frame({withMods(Key::Right, kCmd)});
  frame({withMods(Key::Backspace, kOption)});
  EXPECT_EQ(text(), "one two ");
  frame({withMods(Key::Left, kOption), withMods(Key::Backspace, kCmd)});
  EXPECT_EQ(text(), "two ");  // Cmd+Backspace: everything before the caret on the line
  EXPECT_EQ(state().editor.caret(), 0U);
  frame({withMods(Key::Delete, kCmd)});
  EXPECT_EQ(text(), "");
  frame({withMods(Key::Z, kCmd)});
  EXPECT_EQ(text(), "two ");
}

TEST_F(MacTextFieldTest, CtrlAEKActOnTheLine) {
  constexpr plum::KeyModifiers kCtrlShift{.shift = true, .control = true};
  type(U"one two");
  frame({key(Key::A, /*control=*/true)});
  EXPECT_EQ(state().editor.caret(), 0U);
  EXPECT_FALSE(state().editor.hasSelection());
  frame({key(Key::E, /*control=*/true)});
  EXPECT_EQ(state().editor.caret(), 7U);
  frame({withMods(Key::A, kCtrlShift)});
  EXPECT_EQ(state().editor.selectedText(), "one two");
  frame({key(Key::E, /*control=*/true), withMods(Key::Left, kOption), key(Key::K, /*control=*/true)});
  EXPECT_EQ(text(), "one ");
  frame({key(Key::K, /*control=*/true)});  // nothing after the caret
  EXPECT_EQ(text(), "one ");
  frame({withMods(Key::Delete, kCmd)});    // as Cmd+Delete: what stands before it stays
  EXPECT_EQ(text(), "one ");
  frame({withMods(Key::Z, kCmd)});         // one undo step
  EXPECT_EQ(text(), "one two");
  // Elsewhere Ctrl+E and Ctrl+K are the application's, and Ctrl+A selects all.
  plum::setShortcutStyle(world, plum::ShortcutStyle::Standard);
  int atRoot = 0;
  root.observe<plum::KeyInput>([&](plum::KeyInput&) { ++atRoot; });
  frame({key(Key::E, /*control=*/true), key(Key::K, /*control=*/true), key(Key::A, /*control=*/true)});
  EXPECT_EQ(atRoot, 2);
  EXPECT_EQ(state().editor.selectedText(), "one two");
}

TEST_F(MacTextFieldTest, OptionLettersTypeAndCmdShortcutsBubble) {
  std::vector<plum::KeyEvent> atRoot;
  root.observe<plum::KeyInput>([&](plum::KeyInput& input) { atRoot.push_back(input.event); });
  frame({withMods(Key::E, kOption)});  // Option+E is a dead key: text follows as TextInput
  EXPECT_TRUE(atRoot.empty());
  frame({withMods(Key::S, kCmd)});  // Cmd+S: a global shortcut can have it
  ASSERT_EQ(atRoot.size(), 1U);
  EXPECT_TRUE(plum::primaryModifier(atRoot[0].modifiers, plum::shortcutStyleOf(world)));
}

// A 4-row multi-line field, 150 px wide, at (100, 100).
class MultilineFieldTest : public TextFieldTest {
 protected:
  void SetUp() override {
    TextFieldTest::SetUp();
    field.set<LayoutItem>({SizeRule::fixed(150), SizeRule::fit()});
    TextField& f = field.ensure<TextField>();
    f.multiline = true;
    f.rows = 4;
    frame({key(Key::Tab)});
  }
  float lineHeight() { return plum::detail::textFieldLineHeight(field.get<TextField>(), view().size, font->data()); }
};

TEST_F(MultilineFieldTest, FitHeightIsRowsOfLines) {
  EXPECT_NEAR(field.get<plum::LayoutRect>().size.y, (4.0F * lineHeight()) + 10.0F, 0.01F);
  EXPECT_FLOAT_EQ(field.get<plum::LayoutRect>().size.x, 150.0F);
}

TEST_F(MultilineFieldTest, EnterInsertsLineBreaksAndCtrlEnterSubmits) {
  type(U"ab");
  frame({key(Key::Enter)});
  type(U"cd");
  EXPECT_EQ(text(), "ab\ncd");
  EXPECT_EQ(submits, 0);
  frame({key(Key::Enter, /*control=*/true)});
  EXPECT_EQ(submits, 1);
  frame();
  EXPECT_EQ(state().lines.size(), 2U);
}

TEST_F(MultilineFieldTest, MacCmdArrowsJumpByLineAndTextAndCmdEnterSubmits) {
  plum::setShortcutStyle(world, plum::ShortcutStyle::Mac);
  type(U"abc");
  frame({key(Key::Enter)});
  type(U"def");
  frame({key(Key::Enter)});
  type(U"ghi");
  frame({key(Key::Up)});
  EXPECT_EQ(state().editor.caret(), 7U);  // end of "def"
  frame({withMods(Key::Left, kCmd)});
  EXPECT_EQ(state().editor.caret(), 4U);  // start of that line
  frame({withMods(Key::Right, kCmd)});
  EXPECT_EQ(state().editor.caret(), 7U);
  frame({withMods(Key::Up, kCmd)});
  EXPECT_EQ(state().editor.caret(), 0U);  // start of the text
  frame({withMods(Key::Down, kCmdShift)});
  EXPECT_EQ(state().editor.selectedText(), "abc\ndef\nghi");
  frame({withMods(Key::Down, kCmd), withMods(Key::Backspace, kCmd)});
  EXPECT_EQ(text(), "abc\ndef\n");  // only the last line
  EXPECT_EQ(submits, 0);
  frame({key(Key::Enter, /*control=*/true)});  // Ctrl+Enter is no submit on a Mac
  EXPECT_EQ(submits, 0);
  frame({withMods(Key::Enter, kCmd)});
  EXPECT_EQ(submits, 1);
}

TEST_F(MultilineFieldTest, MacCtrlKErasesToTheLinesEndThenTheLineBreak) {
  plum::setShortcutStyle(world, plum::ShortcutStyle::Mac);
  type(U"abc");
  frame({key(Key::Enter)});
  type(U"def");
  frame({key(Key::Up), key(Key::A, /*control=*/true), key(Key::Right), key(Key::K, /*control=*/true)});
  EXPECT_EQ(text(), "a\ndef");
  frame({key(Key::K, /*control=*/true)});
  EXPECT_EQ(text(), "adef");
  frame({key(Key::E, /*control=*/true)});
  EXPECT_EQ(state().editor.caret(), 4U);
}

TEST_F(MultilineFieldTest, WrapsAtTheInnerWidth) {
  type(U"the quick brown fox jumps over the lazy dog");
  frame();
  ASSERT_GT(state().lines.size(), 1U);
  for (const auto& line : state().lines) {
    std::string_view content = std::string_view{text()}.substr(line.start, line.end - line.start);
    while (!content.empty() && content.back() == ' ') {
      content.remove_suffix(1);  // trailing spaces may hang past the edge
    }
    EXPECT_LE(plum::caretX(*font, content, 16, content.size()), 150.0F - 16.0F);
  }
}

TEST_F(MultilineFieldTest, UpAndDownKeepTheColumn) {
  type(U"abcdef");
  frame({key(Key::Enter)});
  type(U"ab");
  frame({key(Key::Enter)});
  type(U"abcdef");
  frame({key(Key::Left), key(Key::Left)});  // after "abcd" on line 3
  EXPECT_EQ(state().editor.caret(), 14U);
  frame({key(Key::Up)});
  EXPECT_EQ(state().editor.caret(), 9U);   // end of the short "ab" line
  frame({key(Key::Up)});
  EXPECT_EQ(state().editor.caret(), 4U);   // back in the remembered column: after "abcd"
  frame({key(Key::Up)});
  EXPECT_EQ(state().editor.caret(), 0U);   // above the first line: text start...
  frame({key(Key::Down, false, /*shift=*/true)});
  EXPECT_EQ(state().editor.selectedText(), "abcdef\n");  // ...and the column resets to 0
}

TEST_F(MultilineFieldTest, HomeAndEndWorkPerVisualLine) {
  type(U"one\ntwo");
  frame({key(Key::Enter)});
  type(U"three");
  frame({key(Key::Up), key(Key::Home)});
  EXPECT_EQ(state().editor.caret(), 4U);   // start of "two"
  frame({key(Key::End)});
  EXPECT_EQ(state().editor.caret(), 7U);   // end of "two"
  frame({key(Key::Home, /*control=*/true)});
  EXPECT_EQ(state().editor.caret(), 0U);
  frame({key(Key::End, true)});
  EXPECT_EQ(state().editor.caret(), text().size());
}

TEST_F(MultilineFieldTest, ScrollsVerticallyToKeepTheCaretLineVisible) {
  for (int i = 0; i < 8; ++i) {
    type(U"x");
    frame({key(Key::Enter)});
  }
  frame();
  const float inner = field.get<plum::LayoutRect>().size.y - 10.0F;
  EXPECT_NEAR(state().scroll.y, (9.0F * lineHeight()) - inner, 0.01F);
  frame({key(Key::Home, true)});
  EXPECT_EQ(state().scroll.y, 0.0F);
  EXPECT_EQ(state().scroll.x, 0.0F);
}

// Nine lines in a four-row field: the text overflows and the field shows a scrollbar in
// its right padding (the field is x 100..250, its bar strip x 238..250).
class OverflowingFieldTest : public MultilineFieldTest {
 protected:
  void SetUp() override {
    MultilineFieldTest::SetUp();
    for (int i = 0; i < 8; ++i) {
      type(U"x");
      frame({key(Key::Enter)});
    }
    frame();
  }
  void pointerFrame(plum::PointerState p) {
    p.inside = true;
    plum::updateLayout(root, {500, 500}, renderer);
    plum::updateWorldTransforms(root);
    interaction.update(root, p);
    focus.update(root, {}, &interaction);
    plum::updateTextFields(world, interaction, p, time, renderer);
    time += 0.1F;
  }
  glm::vec2 size() { return field.get<plum::LayoutRect>().size; }
  glm::vec4 thumb() { return plum::detail::textFieldScrollbarThumb(view(), size()); }
};

TEST_F(MultilineFieldTest, NoScrollbarWhileTheTextFits) {
  type(U"one line");
  frame();
  EXPECT_EQ(state().scrollRange, 0.0F);
  EXPECT_EQ(plum::detail::textFieldScrollbarThumb(view(), field.get<plum::LayoutRect>().size).w, 0.0F);
}

TEST_F(OverflowingFieldTest, ShowsAThumbAtTheRightThatTracksTheScroll) {
  EXPECT_NEAR(state().scrollRange, (9.0F * lineHeight()) - (size().y - 10.0F), 0.01F);
  EXPECT_EQ(state().scroll.y, state().scrollRange);  // the caret is on the last line
  const glm::vec4 t = thumb();
  EXPECT_EQ(t.x, 150.0F - 2.0F - 4.0F);
  EXPECT_NEAR(t.y + t.w, size().y - 2.0F, 0.01F);  // at the bottom of its track
  EXPECT_NEAR(t.w, (size().y - 4.0F) * (size().y - 10.0F) / (9.0F * lineHeight()), 0.01F);
}

TEST_F(OverflowingFieldTest, TheWheelScrollsAndTheCaretDoesNotPullItBack) {
  const float end = state().scroll.y;
  pointerFrame({.position = {150, 120}, .wheel = {0, 1}});  // up
  EXPECT_NEAR(state().scroll.y, std::max(0.0F, end - (3.0F * lineHeight())), 0.01F);
  const float scrolled = state().scroll.y;
  pointerFrame({.position = {150, 120}});
  EXPECT_EQ(state().scroll.y, scrolled);  // stays, although the caret is out of view
  type(U"y");                             // typing brings the caret back
  EXPECT_EQ(state().scroll.y, state().scrollRange);
}

TEST_F(OverflowingFieldTest, DraggingTheThumbScrollsWithoutMovingTheCaret) {
  const std::size_t caret = state().editor.caret();
  const glm::vec4 t = thumb();
  const glm::vec2 onThumb{100 + 144, 100 + t.y + (t.w * 0.5F)};
  pointerFrame({.position = onThumb});
  EXPECT_TRUE(state().barActive);  // hovering the strip widens the bar
  pointerFrame({.position = onThumb, .primaryDown = true});
  pointerFrame({.position = {onThumb.x, 0}, .primaryDown = true});  // far up
  EXPECT_EQ(state().scroll.y, 0.0F);
  pointerFrame({.position = {onThumb.x, 0}});
  EXPECT_EQ(state().scroll.y, 0.0F);
  EXPECT_EQ(state().editor.caret(), caret);
  EXPECT_FALSE(state().editor.hasSelection());
}

TEST_F(OverflowingFieldTest, PressingBesideTheThumbPages) {
  const glm::vec2 aboveThumb{100 + 144, 100 + 3};
  pointerFrame({.position = aboveThumb});
  const float before = state().scroll.y;
  pointerFrame({.position = aboveThumb, .primaryDown = true});
  const float page = size().y - 10.0F - lineHeight();
  EXPECT_NEAR(state().scroll.y, std::max(0.0F, before - page), 0.01F);
}

TEST_F(TextFieldTest, MultilineFitWidthIsCappedAndThePlaceholderWraps) {
  field.set<LayoutItem>({SizeRule::fit(), SizeRule::fit()});
  TextField& f = field.ensure<TextField>();
  f.multiline = true;
  f.rows = 3;
  f.placeholder = "a very long placeholder that would make the field far too wide";
  frame();
  EXPECT_FLOAT_EQ(field.get<plum::LayoutRect>().size.x, (12.0F * 16.0F) + 1.0F + 16.0F);
  std::vector<plum::Text> texts;
  EXPECT_CALL(renderer, drawText(_)).WillRepeatedly([&](const plum::Text& t) { texts.push_back(t); });
  plum::submitDrawables(root, renderer);
  EXPECT_GT(texts.size(), 1U);  // one per wrapped placeholder line
}

TEST_F(MultilineFieldTest, ATapShorterThanAFrameFocusesAndPlacesTheCaret) {
  type(U"abc\ndef");
  frame({key(Key::Home, /*control=*/true)});  // caret to the start
  const float top = plum::detail::textFieldTextTop(view(), font->data(), field.get<plum::LayoutRect>().size);
  const glm::vec2 p{108.0F + plum::caretX(*font, "de", 16, 2), 100.0F + top + (1.5F * lineHeight())};
  plum::updateLayout(root, {500, 500}, renderer);
  plum::updateWorldTransforms(root);
  const plum::PointerState pointer{.position = p, .inside = true, .pressPosition = p,
                                     .buttonEvents = {{true, p}, {false, p}}};
  interaction.update(root, pointer);
  focus.update(root, {}, &interaction);
  plum::updateTextFields(world, interaction, pointer, time, renderer);
  EXPECT_TRUE(field.has<plum::Focused>());
  EXPECT_EQ(state().editor.caret(), 6U);
  EXPECT_FALSE(state().dragging);
}

TEST_F(MultilineFieldTest, ClickingPicksTheLineAndColumn) {
  type(U"abc\ndef");
  frame();
  const float top = plum::detail::textFieldTextTop(view(), font->data(), field.get<plum::LayoutRect>().size);
  const float afterE = plum::caretX(*font, "de", 16, 2);
  frame({}, {108 + afterE, 100 + top + (1.5F * lineHeight())}, /*down=*/true);
  EXPECT_EQ(state().editor.caret(), 6U);  // "abc\nde|f"
}

// Text without spaces: a line's end is where the next one starts, so the caret has to
// remember which of the two it was put at.
class UnspacedFieldTest : public MultilineFieldTest {
 protected:
  void SetUp() override {
    MultilineFieldTest::SetUp();
    font->setFallbacks({std::make_shared<plum::SlugFont>(
        plum::FontFace{std::filesystem::path{PLUM_TEST_ASSETS_DIR} / "fonts/NotoSansCJK-Regular.otf"})});
    std::u32string text;
    for (int i = 0; i < 20; ++i) {
      text += U'\u65E5';  // 16 px each: 8 on a line of 134 px
    }
    type(text);
    frame();
    ASSERT_EQ(state().lines.size(), 3U);
    ASSERT_EQ(state().lines[0].end, 8U * 3);
  }
  std::size_t caret() { return state().editor.caret(); }
  std::size_t caretLine() { return plum::detail::textFieldCaretLine(view(), state().lines); }
  // Left, top, width, height in the field.
  glm::vec4 caretRect() { return *plum::detail::textFieldCaretRect(view(), field.get<plum::LayoutRect>().size); }
  // In the window, a point given in the field.
  glm::vec2 at(glm::vec2 local) { return plum::transformPoint(field.get<plum::WorldTransform2D>().matrix, local); }
};

TEST_F(UnspacedFieldTest, EndStaysOnItsLine) {
  frame({key(Key::Home, /*control=*/true), key(Key::Down)});
  EXPECT_EQ(caret(), 24U);  // the second line's start
  EXPECT_EQ(caretLine(), 1U);
  EXPECT_NEAR(caretRect().x, 8.0F, 0.01F);
  frame({key(Key::Home, /*control=*/true), key(Key::End)});
  EXPECT_EQ(caret(), 24U);  // the same place in the text, at the first line's end
  EXPECT_EQ(caretLine(), 0U);
  EXPECT_NEAR(caretRect().x, 8.0F + (8 * 16.0F), 0.01F);
  frame({key(Key::End)});
  EXPECT_EQ(caretLine(), 0U);
  frame({key(Key::Down)});  // keeps the column: the second line's end
  EXPECT_EQ(caret(), 48U);
  EXPECT_EQ(caretLine(), 1U);
  frame({key(Key::Up)});
  EXPECT_EQ(caret(), 24U);
  EXPECT_EQ(caretLine(), 0U);
  frame({key(Key::Home)});
  EXPECT_EQ(caret(), 0U);
  // Moving on from there, the next line's start.
  frame({key(Key::End), key(Key::Left), key(Key::Right)});
  EXPECT_EQ(caret(), 24U);
  EXPECT_EQ(caretLine(), 1U);
  frame({key(Key::End, false, /*shift=*/true)});
  EXPECT_EQ(state().editor.selectionStart(), 24U);
  EXPECT_EQ(caret(), 48U);
}

TEST_F(UnspacedFieldTest, TheCaretIsDrawnOnTheLineItIsOn) {
  std::vector<plum::Box> boxes;
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& b) { boxes.push_back(b); });
  frame({key(Key::Home, /*control=*/true), key(Key::End)});
  plum::submitDrawables(root, renderer);
  const auto drawn = std::ranges::find_if(boxes, [](const plum::Box& b) { return b.size.x == 1.5F; });
  ASSERT_NE(drawn, boxes.end());
  EXPECT_NEAR(drawn->center.x, caretRect().x + 0.75F, 0.51F);  // on a whole pixel
  EXPECT_LT(drawn->center.y, 5.0F + lineHeight());
}

TEST_F(UnspacedFieldTest, AClickBehindALineStaysOnIt) {
  for (const float turn : {0.0F, 0.7F}) {
    root.ensure<plum::Transform2D>().rotation = turn;
    frame();
    frame();
    const float top = plum::detail::textFieldTextTop(view(), font->data(), field.get<plum::LayoutRect>().size);
    frame({}, at({8.0F + 132.0F, top + (0.5F * lineHeight())}), true);
    EXPECT_EQ(caret(), 24U) << turn;
    EXPECT_EQ(caretLine(), 0U) << turn;
    // Dragged to the start of the next line: the same offset, shown there.
    frame({}, at({9.0F, top + (1.5F * lineHeight())}), true);
    EXPECT_EQ(caret(), 24U) << turn;
    EXPECT_EQ(caretLine(), 1U) << turn;
    frame({}, at({9.0F + 32.0F, top + (1.5F * lineHeight())}), true);
    EXPECT_EQ(caret(), 30U) << turn;
    EXPECT_EQ(state().editor.selectionStart(), 24U) << turn;
    frame({}, at({9.0F, top}));
    time += 5.0F;  // no double click
  }
}

TEST_F(UnspacedFieldTest, TypingAtALinesEndGoesThere) {
  frame({key(Key::Home, /*control=*/true), key(Key::End)});
  type(U"\u672C");
  frame();
  EXPECT_EQ(caret(), 27U);
  EXPECT_EQ(text().substr(24, 3), "\xE6\x9C\xAC");
  EXPECT_EQ(caretLine(), 1U);  // it wrapped to the second line
}

TEST_F(MultilineFieldTest, DrawsOneClippedTextPerLine) {
  std::vector<plum::Text> texts;
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const plum::Text& t) { texts.push_back(t); });
  type(U"ab\ncd");
  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(texts.size(), 2U);
  EXPECT_EQ(texts[0].utf8, "ab");
  EXPECT_EQ(texts[1].utf8, "cd");
  EXPECT_FLOAT_EQ(texts[1].position.y - texts[0].position.y, lineHeight());
  ASSERT_TRUE(texts[0].clip.has_value());
  EXPECT_FLOAT_EQ(texts[0].clip->min.y, 105.0F);  // vertical padding clips too
}

class ReadOnlyFieldTest : public TextFieldTest {
 protected:
  void SetUp() override {
    TextFieldTest::SetUp();
    field.set<LayoutItem>({SizeRule::fit(), SizeRule::fit()});
    field.set<TextField>({.text = kText, .textSize = 16, .multiline = true, .readOnly = true});
    frame();
    frame({key(Key::Tab)});
  }
  glm::vec2 at(glm::vec2 local) { return plum::transformPoint(field.get<plum::WorldTransform2D>().matrix, local); }

  static constexpr const char* kText = "one two\nthree";
};

TEST_F(ReadOnlyFieldTest, TheUserCannotChangeIt) {
  std::vector<Key> bubbled;
  root.observe<plum::KeyInput>([&](plum::KeyInput& input) { bubbled.push_back(input.event.key); });
  int typed = 0;
  root.observe<plum::TextInput>([&](plum::TextInput&) { ++typed; });
  clipboard.text = "pasted";
  field.ensure<plum::TextFieldState>().editor.selectAll();
  type(U"x");
  frame({key(Key::Backspace), key(Key::Delete), key(Key::Enter), key(Key::X, true), key(Key::V, true), key(Key::Z, true)});
  EXPECT_EQ(text(), kText);
  EXPECT_EQ(changes, 0);
  EXPECT_EQ(submits, 0);
  EXPECT_EQ(clipboard.text, "pasted");
  // All of it is the program's: its undo, say.
  EXPECT_EQ(typed, 1);
  EXPECT_THAT(bubbled, ::testing::ElementsAre(Key::Backspace, Key::Delete, Key::Enter, Key::X, Key::V, Key::Z));
  // The program can.
  field.ensure<TextField>().text = "new";
  field.modified<TextField>();
  frame();
  EXPECT_EQ(state().editor.text(), "new");
}

TEST_F(ReadOnlyFieldTest, KeysSelectAndCopy) {
  frame({key(Key::A, true), key(Key::C, true)});
  EXPECT_EQ(clipboard.text, kText);
  frame({key(Key::Home, true), key(Key::Right, true, true), key(Key::C, true)});
  EXPECT_EQ(clipboard.text, state().editor.selectedText());
  EXPECT_TRUE(clipboard.text.starts_with("one"));
}

TEST_F(ReadOnlyFieldTest, ANewTextLeavesTheReaderWhereTheyAre) {
  EXPECT_EQ(state().editor.caret(), 0U);
  field.set<LayoutItem>({SizeRule::fixed(120), SizeRule::fixed(40)});
  std::string log = "a\nb\nc\nd\ne\nf\ng\nh";
  const auto show = [&] {
    field.ensure<TextField>().text = log;
    field.modified<TextField>();
    frame();
    frame();
  };
  show();
  EXPECT_EQ(state().scroll.y, 0.0F) << "the start, not the end";
  frame({key(Key::Down), key(Key::Down), key(Key::Down)});
  frame();
  const float scrolled = state().scroll.y;
  EXPECT_GT(scrolled, 0.0F);
  log += "\ni";
  show();
  EXPECT_EQ(state().scroll.y, scrolled);
  EXPECT_EQ(state().editor.caret(), 6U);
}

TEST_F(ReadOnlyFieldTest, ADragSelectsAlsoWhenTurned) {
  const float line = plum::detail::textFieldLineHeight(field.get<TextField>(), 16, font->data());
  for (const float turn : {0.0F, 0.7F}) {
    root.ensure<plum::Transform2D>().rotation = turn;
    frame();
    frame({}, at({8.5F, 5.0F + (1.5F * line)}), true);
    frame({}, at({200.0F, 5.0F + (1.5F * line)}), true);
    frame({key(Key::C, true)}, at({200.0F, 5.0F + (1.5F * line)}));
    EXPECT_EQ(clipboard.text, "three") << turn;
    clipboard.text.clear();
    time += 5.0F;  // no double click
  }
}

TEST_F(ReadOnlyFieldTest, FitsItsText) {
  const float line = plum::detail::textFieldLineHeight(field.get<TextField>(), 16, font->data());
  const auto size = [this] { return field.get<plum::LayoutRect>().size; };
  EXPECT_NEAR(size().x, plum::measureText(*font, "one two", 16).width + 1.0F + 16.0F, 1.0F);
  EXPECT_NEAR(size().y, (2 * line) + 10.0F, 1.0F);
  // Another text, another size.
  field.ensure<TextField>().text = "one two\nthree\nfour";
  frame();
  EXPECT_NEAR(size().y, (3 * line) + 10.0F, 1.0F);
  // Too narrow for its lines: they wrap, and it grows.
  field.set<LayoutItem>({SizeRule::fixed(62), SizeRule::fit()});
  frame();
  frame();
  EXPECT_EQ(state().lines.size(), 4U);
  EXPECT_NEAR(size().y, (4 * line) + 10.0F, 1.0F);
  EXPECT_EQ(state().scrollRange, 0.0F);
}

// Its height and that of its lines, added up in another order, differ by a hair.
TEST_F(ReadOnlyFieldTest, HasNoScrollbarWhenItsTextFits) {
  for (int size = 10; size < 30; ++size) {
    field.ensure<TextField>().textSize = static_cast<float>(size) + 0.3F;
    frame();
    frame();
    EXPECT_EQ(state().scrollRange, 0.0F) << size;
    EXPECT_EQ(state().lines.size(), 2U) << size;
  }
}

TEST_F(ReadOnlyFieldTest, TakesNoTextFromInputMethodsAndItsCaretDoesNotBlink) {
  EXPECT_FALSE(field.has<plum::AcceptsText>());
  plum::TextComposition composition{.text = "x"};
  field.emit<plum::TextComposition>(composition);
  EXPECT_FALSE(composition.handled);
  for (int i = 0; i < 12; ++i) {
    frame();
    EXPECT_TRUE(state().caretVisible);
  }
  // Editable again.
  field.ensure<TextField>().readOnly = false;
  field.modified<TextField>();
  EXPECT_TRUE(field.has<plum::AcceptsText>());
  type(U"x");
  EXPECT_EQ(changes, 1);
}

TEST_F(TextFieldTest, BecomingReadOnlyDropsWhatIsComposed) {
  frame({key(Key::Tab)});
  type(U"ab");
  plum::TextComposition composition{.text = "xy", .caret = 2};
  field.emit<plum::TextComposition>(composition);
  field.ensure<TextField>().readOnly = true;
  field.modified<TextField>();
  focus.focus({});
  frame();
  EXPECT_EQ(text(), "ab");
  EXPECT_EQ(plum::detail::textFieldDisplayText(view()), "ab");
}

TEST_F(MultilineFieldTest, PartsOfTheTextHaveTheirColors) {
  struct Drawn {
    std::string text;
    std::vector<plum::TextColorRange> colors;
  };
  std::vector<Drawn> texts;
  std::vector<plum::Box> boxes;
  ON_CALL(renderer, drawText(_)).WillByDefault([&](const plum::Text& t) {
    texts.push_back({std::string{t.utf8}, {t.colors.begin(), t.colors.end()}});
  });
  ON_CALL(renderer, drawBox(_)).WillByDefault([&](const plum::Box& b) { boxes.push_back(b); });
  constexpr glm::vec4 kRed{1, 0, 0, 1};
  constexpr glm::vec4 kGreen{0, 1, 0, 1};
  type(U"abc\ndef");
  // Across the line break, and an underlined one.
  field.ensure<TextField>().spans = {{.begin = 1, .end = 5, .color = kRed}, {.begin = 6, .end = 7, .color = kGreen, .underline = true}};
  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(texts.size(), 2U);
  ASSERT_EQ(texts[0].colors.size(), 1U);
  EXPECT_EQ(texts[0].colors[0].begin, 1U);
  EXPECT_EQ(texts[0].colors[0].end, 3U);
  ASSERT_EQ(texts[1].colors.size(), 2U);
  EXPECT_EQ(texts[1].colors[0].end, 1U);
  EXPECT_EQ(texts[1].colors[1].begin, 2U);
  EXPECT_EQ(texts[1].colors[1].color, kGreen);
  EXPECT_EQ(std::ranges::count_if(boxes, [&](const plum::Box& b) { return b.color == kGreen; }), 1);
  // While an input method composes in front of a part, it moves along.
  frame({key(Key::Home, true)});
  plum::TextComposition composition{.text = "xy", .caret = 2};
  field.emit<plum::TextComposition>(composition);
  texts.clear();
  frame();
  plum::submitDrawables(root, renderer);
  ASSERT_EQ(texts.size(), 2U);
  EXPECT_EQ(texts[0].text, "xyabc");
  EXPECT_EQ(texts[0].colors.at(0).begin, 3U);
}

}  // namespace
