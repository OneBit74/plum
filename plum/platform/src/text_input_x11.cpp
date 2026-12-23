// SPDX-License-Identifier: MPL-2.0
// X11 (XIM), through what nix/glfw-x11-preedit.patch adds to GLFW: what is composed and which
// keys the input method uses. Input methods without preedit callbacks, and a GLFW without
// the patch, work as GLFW has it: they show the text themselves and hand over what is
// accepted.
#include "text_input.hpp"

#include <cmath>
#include <map>
#include <optional>
#include <span>
#include <string>

#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_X11
#include <GLFW/glfw3native.h>

#include "xim_preedit.hpp"

namespace plum::detail {

void prepareTextInput() {}

#if defined(GLFW_X11_PREEDIT_CALLBACKS)
static_assert(XimPreedit::kReverse == XIMReverse && XimPreedit::kHighlight == XIMHighlight);
static_assert(static_cast<int>(XimPreedit::CaretMove::Forward) == XIMForwardChar);
static_assert(static_cast<int>(XimPreedit::CaretMove::Backward) == XIMBackwardChar);
static_assert(static_cast<int>(XimPreedit::CaretMove::LineStart) == XIMLineStart);
static_assert(static_cast<int>(XimPreedit::CaretMove::LineEnd) == XIMLineEnd);
static_assert(static_cast<int>(XimPreedit::CaretMove::Absolute) == XIMAbsolutePosition);

namespace {

struct WindowState {
  std::vector<InputEvent>* events{nullptr};
  XimPreedit preedit;
  std::optional<TextInputArea> area;
};

std::map<GLFWwindow*, WindowState>& windows() {
  static std::map<GLFWwindow*, WindowState> states;
  return states;
}

int onPreedit(GLFWwindow* window, const GLFWx11preedit* change) {
  const auto found = windows().find(window);
  if (found == windows().end()) {
    return 0;
  }
  WindowState& state = found->second;
  const std::size_t count = change->count > 0 ? static_cast<std::size_t>(change->count) : 0;
  std::u32string text;
  if (change->characters != nullptr) {
    text.assign(change->characters, change->characters + count);
  }
  const std::span<const XimPreedit::Feedback> feedback{change->feedback, change->feedback != nullptr ? count : 0};
  switch (change->action) {
    case GLFW_X11_PREEDIT_CLEARED:
      state.preedit.clear(*state.events);
      break;
    case GLFW_X11_PREEDIT_DRAWN:
      if (change->characters == nullptr && count > 0) {
        state.preedit.mark(change->first, feedback, change->caret, *state.events);
      } else {
        state.preedit.draw(change->first, change->removed, text, feedback, change->caret, *state.events);
      }
      break;
    case GLFW_X11_PREEDIT_CARET:
      return state.preedit.moveCaret(change->direction, change->caret, *state.events);
    case GLFW_X11_PREEDIT_COMMIT:
      return state.preedit.accept(text, *state.events) ? 0 : 1;
    default:
      break;
  }
  return 0;
}

// Talking to the input method also takes in what it sent meanwhile, outside of
// glfwPollEvents(): then a frame has to come for it.
class WakeForEvents {
 public:
  explicit WakeForEvents(const std::vector<InputEvent>& events) : events_(events), before_(events.size()) {}
  ~WakeForEvents() {
    if (events_.size() != before_) {
      glfwPostEmptyEvent();
    }
  }
  WakeForEvents(const WakeForEvents&) = delete;
  WakeForEvents& operator=(const WakeForEvents&) = delete;

 private:
  const std::vector<InputEvent>& events_;
  std::size_t before_;
};

}  // namespace

void connectTextInput(GLFWwindow* window, std::vector<InputEvent>* events) {
  if (glfwGetPlatform() != GLFW_PLATFORM_X11) {
    return;  // Wayland: GLFW has no input methods there; the others here know no such window
  }
  windows()[window].events = events;
  glfwSetX11PreeditCallback(window, onPreedit);
}

void disconnectTextInput(GLFWwindow* window) {
  if (windows().erase(window) != 0) {
    glfwSetX11PreeditCallback(window, nullptr);
  }
}

void setTextInput(GLFWwindow* window, const std::optional<TextInputArea>& area) {
  const auto found = windows().find(window);
  if (found == windows().end() || found->second.area == area) {
    return;
  }
  WindowState& state = found->second;
  const WakeForEvents wake{*state.events};
  if (!area) {
    cancelComposition(window);
  } else {
    // Its windows open below the caret's line.
    glfwSetX11PreeditSpot(window, static_cast<int>(std::lround(area->position.x)),
                          static_cast<int>(std::lround(area->position.y + area->size.y)));
  }
  if (area.has_value() != state.area.has_value()) {
    glfwSetX11TextInput(window, area ? GLFW_TRUE : GLFW_FALSE);
  }
  state.area = area;
}

void cancelComposition(GLFWwindow* window) {
  const auto found = windows().find(window);
  if (found == windows().end() || !found->second.preedit.composing()) {
    return;
  }
  const WakeForEvents wake{*found->second.events};
  found->second.preedit.cancel();
  glfwResetX11Preedit(window);
}

#else

void connectTextInput(GLFWwindow* /*window*/, std::vector<InputEvent>* /*events*/) {}
void disconnectTextInput(GLFWwindow* /*window*/) {}
void setTextInput(GLFWwindow* /*window*/, const std::optional<TextInputArea>& /*area*/) {}
void cancelComposition(GLFWwindow* /*window*/) {}

#endif

}  // namespace plum::detail
