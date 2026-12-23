// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "plum/platform/input.hpp"

namespace plum {

/// A button as the user finds it on the gamepad ("LB", "D-pad up"), for hints and settings.
[[nodiscard]] constexpr std::string_view gamepadButtonName(GamepadButton button) {
  constexpr std::array<std::string_view, kGamepadButtons> kNames{
      "A", "B", "X", "Y", "LB", "RB", "Back", "Start", "Guide", "Left stick", "Right stick",
      "D-pad up", "D-pad right", "D-pad down", "D-pad left"};
  return kNames.at(static_cast<std::size_t>(button));
}

/// A gamepad: which buttons are held and where its sticks and triggers are.
struct Gamepad {
  int id{0};         // stays the same while it is connected
  std::string name{};  // as the system or browser calls it
  std::uint32_t buttons{0};  // a bit per GamepadButton, see down()
  glm::vec2 leftStick{0.0F};   // -1 to 1, x > 0: right, y > 0: down (as everywhere in the UI)
  glm::vec2 rightStick{0.0F};
  float leftTrigger{0.0F};  // 0 to 1
  float rightTrigger{0.0F};

  [[nodiscard]] static constexpr std::uint32_t bit(GamepadButton button) {
    return std::uint32_t{1} << static_cast<unsigned>(button);
  }
  [[nodiscard]] constexpr bool down(GamepadButton button) const { return (buttons & bit(button)) != 0; }

  friend bool operator==(const Gamepad&, const Gamepad&) = default;
};

/// A stick at rest is hardly ever at 0: this much of its way counts as nothing, and the rest
/// is stretched so that it begins at 0 and still reaches 1.
inline constexpr float kStickDeadZone = 0.2F;
inline constexpr float kTriggerDeadZone = 0.05F;
[[nodiscard]] inline glm::vec2 withDeadZone(glm::vec2 stick) {
  const float length = glm::length(stick);
  return length > kStickDeadZone ? stick / length * std::min((length - kStickDeadZone) / (1.0F - kStickDeadZone), 1.0F)
                                 : glm::vec2{0.0F};
}
[[nodiscard]] inline float withDeadZone(float trigger) {
  return std::clamp((trigger - kTriggerDeadZone) / (1.0F - kTriggerDeadZone), 0.0F, 1.0F);
}

[[nodiscard]] inline Gamepad withDeadZones(Gamepad pad) {
  pad.leftStick = withDeadZone(pad.leftStick);
  pad.rightStick = withDeadZone(pad.rightStick);
  pad.leftTrigger = withDeadZone(pad.leftTrigger);
  pad.rightTrigger = withDeadZone(pad.rightTrigger);
  return pad;
}

/// Turns what the gamepads report at each poll into their state (dead zones applied) and
/// events. One per window: a window without the keyboard focus sees its gamepads at rest, and
/// what is held when it gets the focus counts only once it was let go.
class GamepadTracker {
 public:
  /// `raw`: the connected gamepads as they are now. `active`: whether the window has the focus.
  void update(std::span<const Gamepad> raw, bool active) {
    std::vector<Gamepad> now;
    for (const Gamepad& pad : raw) {
      Waiting& waiting = waitingOf(pad.id);
      now.push_back(reported(pad, waiting, active));
    }
    for (const Gamepad& pad : now) {
      const auto before = std::ranges::find(pads_, pad.id, &Gamepad::id);
      if (before == pads_.end()) {
        events_.push_back({.gamepad = pad.id, .action = GamepadAction::Connected});
      }
      addButtons(pad, before == pads_.end() ? 0 : before->buttons);
    }
    for (const Gamepad& pad : pads_) {
      if (!std::ranges::contains(now, pad.id, &Gamepad::id)) {
        Gamepad gone = pad;
        gone.buttons = 0;
        addButtons(gone, pad.buttons);  // what was held is let go
        events_.push_back({.gamepad = pad.id, .action = GamepadAction::Disconnected});
        std::erase_if(waiting_, [&pad](const Waiting& w) { return w.id == pad.id; });
      }
    }
    moved_ = now != pads_;
    pads_ = std::move(now);
  }

  [[nodiscard]] std::span<const Gamepad> gamepads() const { return pads_; }
  /// Whether the last update() found anything other than the one before.
  [[nodiscard]] bool changed() const { return moved_; }
  /// The events since the last call, in order.
  [[nodiscard]] std::vector<GamepadEvent> takeEvents() { return std::exchange(events_, {}); }

 private:
  // What was held when the window had no focus, and has not been let go since.
  struct Waiting {
    int id{0};
    std::uint32_t buttons{0};
    bool leftStick{false};
    bool rightStick{false};
    bool leftTrigger{false};
    bool rightTrigger{false};
  };

  Waiting& waitingOf(int id) {
    const auto found = std::ranges::find(waiting_, id, &Waiting::id);
    return found != waiting_.end() ? *found : waiting_.emplace_back(Waiting{.id = id});
  }

  static Gamepad reported(const Gamepad& raw, Waiting& waiting, bool active) {
    Gamepad pad = withDeadZones(raw);
    waiting.buttons = active ? waiting.buttons & raw.buttons : raw.buttons;
    pad.buttons &= ~waiting.buttons;
    const auto hold = [active](bool& waits, auto& value) {
      const bool away = value != std::remove_reference_t<decltype(value)>{};
      waits = away && (waits || !active);
      if (waits) {
        value = {};
      }
    };
    hold(waiting.leftStick, pad.leftStick);
    hold(waiting.rightStick, pad.rightStick);
    hold(waiting.leftTrigger, pad.leftTrigger);
    hold(waiting.rightTrigger, pad.rightTrigger);
    return pad;
  }

  void addButtons(const Gamepad& pad, std::uint32_t before) {
    for (int i = 0; i < kGamepadButtons; ++i) {
      const auto button = static_cast<GamepadButton>(i);
      if (pad.down(button) != ((before & Gamepad::bit(button)) != 0)) {
        events_.push_back({.gamepad = pad.id,
                           .action = pad.down(button) ? GamepadAction::Pressed : GamepadAction::Released,
                           .button = button});
      }
    }
  }

  std::vector<Gamepad> pads_;
  std::vector<Waiting> waiting_;
  std::vector<GamepadEvent> events_;
  bool moved_{false};
};

}  // namespace plum
