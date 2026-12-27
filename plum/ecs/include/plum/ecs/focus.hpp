// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "plum/ecs/interaction.hpp"
#include "plum/platform/gamepad.hpp"
#include "plum/platform/input.hpp"

namespace plum {

/// Tag: the entity can take keyboard focus (by Tab or by clicking it).
struct Focusable {};
/// Tag on a Focusable entity: clicks and code (requestFocus) can focus it, but Tab and
/// Shift+Tab pass over it (HTML's tabindex="-1"). Groups that are one Tab stop with arrow
/// keys inside (radio groups, tab bars) put it on all but their current item.
struct OutOfTabOrder {};
/// On an Interactive and Focusable control with a value that keys change, as a slider's: Enter
/// and Space are no click on it, and while it has the focus the containers around it do not
/// scroll by the keys that are its own: the arrows along the axes named here, PageUp, PageDown,
/// Home and End. The axes are the control's own, turned with it (localArrow() tells which arrow
/// is which). Its KeyInput handler changes the value. If Accessible gives it a number, screen
/// readers can change it too (AdjustRequested).
struct Adjustable {
  bool horizontal{true};
  bool vertical{false};

  friend bool operator==(const Adjustable&, const Adjustable&) = default;
};
/// Tag on a part of a control that takes the pointer itself (a slider's knob, a star of a
/// rating): a press on it focuses the entity it is in, as one beside it does.
struct FocusesParent {};
/// Tag maintained by FocusManager: the entity has keyboard focus.
struct Focused {};
/// Tag: the entity edits text, so Enter and Space reach it as input instead of
/// activating it like a button.
struct AcceptsText {};
/// Tag: pressing this entity or anything inside it leaves focus where it is (scrollbars,
/// a dropdown's popup list).
struct KeepsFocus {};
/// Tag on what has the rows of a list (the container of bindEach(), the ListView of bindList(),
/// the TableView of bindTable()): when an item is removed and its row has or holds the focus,
/// the focus goes to the next row that stays, else to the one before, and there to the same
/// control as in the row that goes (to its "Remove" button, say). Without it the focus is lost
/// with the row. A program that asked for the focus elsewhere meanwhile (requestFocus) gets that.
struct FocusMovesToNextRow {};
/// Tag: no focus ring around this entity while it has focus (a popup menu showing its own
/// highlight).
struct NoFocusRing {};

/// World singleton: asks the FocusManager to move focus at its next update, for code that
/// has no FocusManager at hand (widgets). An invalid target clears focus. Use
/// requestFocus() (safe inside event handlers); the FocusManager applies it once.
struct FocusRequest {
  flecs::entity target{};
  bool pending{false};
};
void requestFocus(const flecs::world& world, flecs::entity target);

/// An arrow key in a control's own coordinates, as it is drawn: the axis that lies closest to
/// where the arrow points (0: x, 1: y) and whether it goes up (1) or down (-1) along it. On a
/// slider turned upright, Up or Down move the knob.
struct LocalArrow {
  int axis{0};
  float sign{1.0F};
};
/// `key` for `control`; nullopt when it is no arrow.
[[nodiscard]] std::optional<LocalArrow> localArrow(flecs::entity control, Key key);

/// Events emitted on entities (subscribe with entity.observe<T>(...)).
struct FocusGained {};
struct FocusLost {};
/// A key event while the entity has focus (Tab presses are used for navigation). Bubbles
/// to the ancestors until an observer sets `handled`; with nothing focused it goes to the
/// scene root, so observers on the root act as global shortcuts. Shortcuts compare
/// `event.key` (what the key types), controls that go by position `event.place` (KeyEvent).
struct KeyInput {
  KeyEvent event;
  bool handled{false};
};
/// A gamepad's button went down or up while the entity has focus, or a gamepad came or went;
/// bubbles like KeyInput. Set `handled` and the button does nothing else (FocusNavigation).
struct GamepadInput {
  GamepadEvent event;
  bool handled{false};
};
/// A typed character while the entity has focus; bubbles like KeyInput.
struct TextInput {
  char32_t codepoint{};
  bool handled{false};
};
/// The text an input method is composing changed while the entity has focus (see
/// CompositionEvent; empty: it ended); bubbles like KeyInput. Input methods are on
/// while an AcceptsText entity has focus (not for password fields).
struct TextComposition {
  std::string text;
  std::size_t caret{};
  std::size_t clauseStart{};  // the clause being converted (bytes; equal: none)
  std::size_t clauseEnd{};
  bool handled{false};
};

/// The focus ring's look (a world singleton; defaults apply when it is not set). The ring
/// is an entity the FocusManager keeps as a child of the focused entity: an outline
/// `gap` pixels around its LayoutRect (or box/image), `zOffset` above it. As a child it
/// moves, clips (scroll containers) and stacks (windows) with the focused entity.
struct FocusRingStyle {
  bool enabled{true};
  float gap{2.0F};
  float width{2.0F};
  std::optional<glm::vec4> color{};  // unset: the theme's Focus color
  float zOffset{100.0F};
};
/// Tag of the focus ring entity (created by the FocusManager; one per world). Code that
/// walks the focused entity's children sees it.
struct FocusRing {};

/// The editing shortcut conventions widgets follow (a world singleton): Mac (Cmd/Option)
/// or Standard (Ctrl). Unset, the host's style applies (`hostShortcutStyle()`: Mac on macOS
/// and in browsers on Apple devices).
struct KeyboardShortcuts {
  ShortcutStyle style{hostShortcutStyle()};
};
[[nodiscard]] ShortcutStyle shortcutStyleOf(const flecs::world& world);
void setShortcutStyle(const flecs::world& world, ShortcutStyle style);

/// Moving the focus to the control next to it (a world singleton; defaults apply when it is
/// not set).
struct FocusNavigation {
  /// The arrow keys do it, as an addition to Tab, when the focused control has no use for
  /// them (and is no text field): see FocusManager::moveFocus(). They then scroll only where
  /// there is no control to go to.
  bool arrowKeys{false};
  /// Gamepads work the UI: the D-pad and the left stick are arrow keys that move the focus,
  /// repeating while held, A is Enter, B is Escape, and the bumpers are Shift+Tab and Tab.
  /// Turn it off while the program uses them itself (IWindow::gamepads(), GamepadInput), as a
  /// game does while no menu is open.
  bool gamepad{true};
};

/// What FocusManager::update() needs of the gamepads besides their events.
struct GamepadsNow {
  std::span<const Gamepad> gamepads{};  // for the left stick
  double seconds{std::numeric_limits<double>::quiet_NaN()};  // monotonic; NaN: held ones do not repeat
};

enum class FocusDirection : std::uint8_t { Left,
                                           Right,
                                           Up,
                                           Down };

/// Keyboard focus for one scene: Tab / Shift+Tab move through Focusable, visible entities
/// in scene order (wrapping), a press on a Focusable entity focuses it and a press
/// anywhere else clears focus. Key and text events go to the focused entity and bubble up
/// (see KeyInput); with nothing focused they go to `root`. Escape that nobody handled
/// clears focus. Enter or Space on a focused entity that is Interactive but not
/// AcceptsText emits Click (keyboard activation). Gamepads do the same by their own buttons
/// (FocusNavigation::gamepad). Focus is dropped when the entity is
/// deleted or hidden.
class FocusManager {
 public:
  /// Call once per frame after PointerInteraction::update() (pass null to ignore the
  /// pointer), with the events from IWindow::inputEvents().
  void update(flecs::entity root, std::span<const InputEvent> events,
              const PointerInteraction* pointer, const GamepadsNow& gamepads = {});

  /// Moves focus to `entity` (or clears it for an invalid entity), emitting
  /// FocusLost/FocusGained. The windows around it (StackingContexts with raiseOnPress)
  /// come to the front, as for a press: Tab into a window behind another raises it.
  void focus(flecs::entity entity);
  [[nodiscard]] flecs::entity focused() const { return focused_; }
  /// Moves the focus to the nearest control in a direction, as they are drawn, without
  /// wrapping; the entities Tab stops at count. It looks among the controls in the scroll
  /// container around the focused one first, then in the window, then in all of `root`; a
  /// container without one scrolls that way as far as it goes. Inside a modal it stays
  /// there. With nothing focused the first visible control takes the focus. Returns whether
  /// anything moved. Positions are those of the last updateWorldTransforms().
  bool moveFocus(flecs::entity root, FocusDirection direction);
  /// The window lost the keyboard: a key held since before (Alt+Tab) was not for it.
  void windowLostKeyboard() {
    altHeld_ = false;
    padHeld_.reset();
  }
  /// Whether the last update() moved the focus, or gave a control a key, for a stick or for
  /// a D-pad held down (without an event in its input).
  [[nodiscard]] bool movedByHeldGamepad() const { return movedByHeld_; }
  /// The focus ring entity (invalid before the first update).
  [[nodiscard]] flecs::entity ring() const { return ring_; }

 private:
  void moveInTabOrder(flecs::entity root, bool backwards);
  void updateRing(const flecs::world& world);
  void followModals(flecs::entity modal);

  flecs::entity focused_;
  bool wasFocusable_{false};  // focused_ was Focusable when it got the focus (code may focus anything)
  flecs::entity ring_;
  // The body of update() for one key; `fromGamepad`: a button stands for it.
  void deliverKey(flecs::entity root, flecs::entity modal, const KeyEvent& key, bool fromGamepad = false);
  void deliverGamepad(flecs::entity root, flecs::entity modal, const GamepadEvent& event);
  void followStick(flecs::entity root, flecs::entity modal, std::span<const Gamepad> gamepads);
  void moveByGamepad(flecs::entity root, flecs::entity modal, FocusDirection direction, KeyAction action);
  void repeatHeldGamepad(flecs::entity root, flecs::entity modal, double seconds);

  // The direction a gamepad holds, and when it moves the focus again (NaN: unset yet).
  struct PadHeld {
    FocusDirection direction{FocusDirection::Down};
    bool stick{false};  // else the D-pad
    double next{std::numeric_limits<double>::quiet_NaN()};
  };
  std::optional<PadHeld> padHeld_;
  std::optional<FocusDirection> stick_;  // where the left stick is pushed
  bool movedByHeld_{false};
  bool altHeld_{false};  // the left Alt key, with nothing else since it went down
  /// Shown modals from the first opened on, each with what was focused when it opened
  /// (focus goes back there when it closes).
  std::vector<std::pair<flecs::entity, flecs::entity>> modals_;
};

namespace detail {
/// Tag on a control that Enter and Space do not click though it is not Adjustable (a read-only
/// text field): they only go to the observers around it.
struct NotActivated {};

/// How much larger than its rectangle a control is for the focus ring, on each side: parts
/// reach out of it (a slider's knob).
struct FocusRingMargin {
  glm::vec2 size{0.0F};  // negative: that much inside it
};

/// Tag on something focusable with controls in it (a table's cell): Tab passes over them until
/// the focus is on one of them.
struct HoldsTabStops {};

/// On an Interactive entity that is not Focusable itself: what a press on it focuses, given the
/// place in window pixels (a table's row: the cell there). Invalid: nothing.
struct PressFocuses {
  flecs::entity (*at)(flecs::entity pressed, glm::vec2 point){nullptr};
};
}  // namespace detail

}  // namespace plum
