// SPDX-License-Identifier: MPL-2.0
// Which key a place of the keyboard is in different layouts (KeyLayout), and that shortcuts go
// by that key.

#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "plum/ecs/focus.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/platform/host_input.hpp"
#include "plum/platform/key_layout.hpp"
#include "ui_fixture.hpp"

namespace {

using namespace plum;

// The rows of a US keyboard, and what other layouts type there without Shift.
constexpr std::u32string_view kPlaces = U"`1234567890-=qwertyuiop[]\\asdfghjkl;'zxcvbnm,./";

KeyLayout layoutOf(std::u32string_view typed) {
  EXPECT_EQ(typed.size(), kPlaces.size());
  return KeyLayout::of([typed](Key place) {
    for (std::size_t i = 0; i < kPlaces.size(); ++i) {
      if (keyOfCharacter(kPlaces[i]) == place) {
        return typed[i];
      }
    }
    return U'\0';
  });
}

TEST(KeyLayoutTest, AUsKeyboardIsItself) {
  const KeyLayout us = layoutOf(kPlaces);
  for (int i = 0; i <= static_cast<int>(Key::GraveAccent); ++i) {
    EXPECT_EQ(us.keyAt(static_cast<Key>(i)), static_cast<Key>(i));
    EXPECT_EQ(KeyLayout{}.keyAt(static_cast<Key>(i)), static_cast<Key>(i));
  }
}

TEST(KeyLayoutTest, AGermanKeyboardHasZAndYExchangedAndItsOwnSigns) {
  const KeyLayout german = layoutOf(U"^1234567890ß´qwertzuiopü+#asdfghjklöäyxcvbnm,.-");
  EXPECT_EQ(german.keyAt(Key::Y), Key::Z);
  EXPECT_EQ(german.keyAt(Key::Z), Key::Y);
  EXPECT_EQ(german.keyAt(Key::Slash), Key::Minus);     // left of the right Shift
  EXPECT_EQ(german.keyAt(Key::Minus), Key::Unknown);   // the sharp s is no second minus
  EXPECT_EQ(german.keyAt(Key::Semicolon), Key::Semicolon);  // an umlaut keeps its place's name
  EXPECT_EQ(german.keyAt(Key::Escape), Key::Escape);
}

TEST(KeyLayoutTest, AFrenchKeyboardMovesLettersAndKeepsItsDigits) {
  const KeyLayout french = layoutOf(U"²&é\"'(-è_çà)=azertyuiop^$*qsdfghjklmùwxcvbn,;:!");
  EXPECT_EQ(french.keyAt(Key::Q), Key::A);
  EXPECT_EQ(french.keyAt(Key::A), Key::Q);
  EXPECT_EQ(french.keyAt(Key::W), Key::Z);
  EXPECT_EQ(french.keyAt(Key::Semicolon), Key::M);
  EXPECT_EQ(french.keyAt(Key::M), Key::Comma);
  EXPECT_EQ(french.keyAt(Key::Num4), Key::Num4);  // types an apostrophe without Shift
  EXPECT_EQ(french.keyAt(Key::Num6), Key::Num6);  // a minus
  EXPECT_EQ(french.keyAt(Key::Minus), Key::Minus);
}

TEST(KeyLayoutTest, LayoutsWithoutLatinLettersGoByThePlace) {
  const KeyLayout russian = layoutOf(U"ё1234567890-=йцукенгшщзхъ\\фывапролджэячсмитьбю.");
  EXPECT_EQ(russian.keyAt(Key::Z), Key::Z);
  EXPECT_EQ(russian.keyAt(Key::Slash), Key::Slash);
  // Hebrew types signs where a US keyboard has letters: still no other keys.
  const KeyLayout hebrew = layoutOf(U";1234567890-=/'קראטוןםפ][\\שדגכעיחלךף,זסבהנמצתץ.");
  EXPECT_EQ(hebrew.keyAt(Key::Q), Key::Q);
  EXPECT_EQ(hebrew.keyAt(Key::W), Key::W);
}

TEST(KeyLayoutTest, TheTurkishDotlessIIsNotI) {
  const KeyLayout turkish = layoutOf(U"\"1234567890*-qwertyuıopğü,asdfghjklşizxcvbnmöç.");
  EXPECT_EQ(turkish.keyAt(Key::Apostrophe), Key::I);
  EXPECT_EQ(turkish.keyAt(Key::I), Key::Unknown);
}

TEST(KeyLayoutTest, ABrowsersKeyEventsGiveTheSameKeys) {
  using detail::keyFromBrowser;
  // German: Ctrl+Z, Ctrl+Shift+Z, an umlaut, the minus.
  EXPECT_EQ(keyFromBrowser(Key::Y, Key::Z, U'z', true), Key::Z);
  EXPECT_EQ(keyFromBrowser(Key::Y, Key::Z, U'Z', false), Key::Z);
  EXPECT_EQ(keyFromBrowser(Key::Semicolon, Key::GraveAccent, U'ö', true), Key::Semicolon);
  EXPECT_EQ(keyFromBrowser(Key::Slash, Key::Minus, U'-', true), Key::Minus);
  // French digits, with and without Shift.
  EXPECT_EQ(keyFromBrowser(Key::Num4, Key::Num4, U'\'', true), Key::Num4);
  EXPECT_EQ(keyFromBrowser(Key::Num4, Key::Num4, U'4', false), Key::Num4);
  // Russian and Hebrew: the place. Option on a Mac types something else.
  EXPECT_EQ(keyFromBrowser(Key::Z, Key::Z, U'я', true), Key::Z);
  EXPECT_EQ(keyFromBrowser(Key::Q, Key::Q, U'/', true), Key::Q);
  EXPECT_EQ(keyFromBrowser(Key::Z, Key::Z, U'Ω', false), Key::Z);
  // Keys that type nothing, and a dead key.
  EXPECT_EQ(keyFromBrowser(Key::Left, Key::Left, 0, true), Key::Left);
  EXPECT_EQ(keyFromBrowser(Key::GraveAccent, Key::GraveAccent, 0, true), Key::GraveAccent);
}

class KeyPlaceTest : public testing_support::UiFixture {};

TEST_F(KeyPlaceTest, ShortcutsGoByTheKeyAndGamesReadThePlace) {
  setShortcutStyle(world, ShortcutStyle::Standard);
  const flecs::entity field = spawn(root, TextField{}, LayoutItem{SizeRule::fixed(200), SizeRule::fit()});
  std::vector<KeyEvent> bubbled;
  root.observe<KeyInput>([&bubbled](KeyInput& input) { bubbled.push_back(input.event); });
  HostInput input;
  const auto step = [&] {
    ui.update(root, uiInput(input, 0.0F), renderer);
    input.nextFrame();
  };
  step();
  ui.focus().focus(field);
  input.text(U'a');
  step();
  EXPECT_EQ(field.get<TextField>().text(), "a");
  // The Z of a German keyboard lies where a US one has Y.
  input.setModifiers({.control = true});
  input.key(Key::Z, KeyAction::Press, Key::Y);
  step();
  EXPECT_EQ(field.get<TextField>().text(), "");
  // The W of a French keyboard's movement keys: a Z; and an event without a place.
  ui.focus().focus({});
  input.setModifiers({});
  bubbled.clear();
  input.key(Key::Z, KeyAction::Press, Key::W);
  step();
  const std::vector<InputEvent> byHand{KeyEvent{.key = Key::D}};
  ui.update(root, {.events = byHand}, renderer);
  ASSERT_EQ(bubbled.size(), 2U);
  EXPECT_EQ(bubbled[0].key, Key::Z);
  EXPECT_EQ(bubbled[0].place, Key::W);
  EXPECT_EQ(bubbled[1].place, Key::D);
}

}  // namespace
