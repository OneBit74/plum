// SPDX-License-Identifier: MPL-2.0
#include "gamepads.hpp"

#include <array>
#include <cstdlib>

#include <GLFW/glfw3.h>

#if defined(__EMSCRIPTEN__)
#include <emscripten/em_js.h>
#endif

namespace plum::detail {

#if defined(__EMSCRIPTEN__)

namespace {

constexpr int kNumbers = 8;  // per gamepad: index, buttons as bits, sticks, triggers

// clang-format off: it takes the scripts for C++ and breaks them (=== becomes == =)
EM_JS_DEPS(plum_gamepads, "$stringToNewUTF8");
// Writes the gamepads with the standard layout, kNumbers floats each; returns how many. The
// bits are GamepadButton's; browsers count the buttons in another order, triggers among them.
EM_JS(int, plum_read_gamepads, (float* out, int most), {
  if (!navigator.getGamepads) return 0;
  let pads;
  try {
    pads = navigator.getGamepads();
  } catch (error) {
    return 0;  // a frame that may not have them
  }
  const order = [0, 1, 2, 3, 4, 5, 8, 9, 16, 10, 11, 12, 15, 13, 14];
  let count = 0;
  for (const pad of pads) {
    if (!pad || !pad.connected || pad.mapping !== "standard" || count === most) continue;
    let bits = 0;
    order.forEach((button, bit) => {
      if (pad.buttons[button] && pad.buttons[button].pressed) bits |= 1 << bit;
    });
    const value = (button) => (pad.buttons[button] ? pad.buttons[button].value : 0);
    const numbers = [pad.index, bits, pad.axes[0], pad.axes[1], pad.axes[2], pad.axes[3], value(6), value(7)];
    numbers.forEach((number, i) => { HEAPF32[(out >> 2) + count * 8 + i] = number || 0; });
    ++count;
  }
  return count;
});
EM_JS(char*, plum_gamepad_name, (int index), {
  const pad = navigator.getGamepads()[index];
  return stringToNewUTF8(pad ? pad.id : "");
});
// clang-format on

}  // namespace

std::vector<Gamepad> readGamepads() {
  constexpr int kMost = 8;
  std::array<float, static_cast<std::size_t>(kMost * kNumbers)> numbers{};
  std::vector<Gamepad> pads;
  const int count = plum_read_gamepads(numbers.data(), kMost);
  for (int i = 0; i < count; ++i) {
    const float* n = numbers.data() + (static_cast<std::ptrdiff_t>(i) * kNumbers);
    char* name = plum_gamepad_name(static_cast<int>(n[0]));
    pads.push_back({.id = static_cast<int>(n[0]),
                    .name = name,
                    .buttons = static_cast<std::uint32_t>(n[1]),
                    .leftStick = {n[2], n[3]},
                    .rightStick = {n[4], n[5]},
                    .leftTrigger = n[6],
                    .rightTrigger = n[7]});
    std::free(name);  // NOLINT(cppcoreguidelines-no-malloc): the page's stringToNewUTF8()
  }
  return pads;
}

#else

Gamepad gamepadOf(const GLFWgamepadstate& state) {
  // GamepadButton has GLFW's order.
  static_assert(static_cast<int>(GamepadButton::Guide) == GLFW_GAMEPAD_BUTTON_GUIDE);
  static_assert(static_cast<int>(GamepadButton::Up) == GLFW_GAMEPAD_BUTTON_DPAD_UP);
  static_assert(kGamepadButtons == GLFW_GAMEPAD_BUTTON_LAST + 1);
  Gamepad pad;
  for (int i = 0; i < kGamepadButtons; ++i) {
    if (state.buttons[i] == GLFW_PRESS) {
      pad.buttons |= Gamepad::bit(static_cast<GamepadButton>(i));
    }
  }
  pad.leftStick = {state.axes[GLFW_GAMEPAD_AXIS_LEFT_X], state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y]};
  pad.rightStick = {state.axes[GLFW_GAMEPAD_AXIS_RIGHT_X], state.axes[GLFW_GAMEPAD_AXIS_RIGHT_Y]};
  // From -1, let go, to 1.
  pad.leftTrigger = (state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] + 1.0F) * 0.5F;
  pad.rightTrigger = (state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] + 1.0F) * 0.5F;
  return pad;
}

std::vector<Gamepad> readGamepads() {
  std::vector<Gamepad> pads;
  for (int slot = GLFW_JOYSTICK_1; slot <= GLFW_JOYSTICK_LAST; ++slot) {
    GLFWgamepadstate state;
    if (glfwJoystickIsGamepad(slot) != GLFW_TRUE || glfwGetGamepadState(slot, &state) != GLFW_TRUE) {
      continue;
    }
    Gamepad pad = gamepadOf(state);
    pad.id = slot;
    const char* name = glfwGetGamepadName(slot);
    pad.name = name != nullptr ? name : "";
    pads.push_back(std::move(pad));
  }
  return pads;
}

#endif

}  // namespace plum::detail
