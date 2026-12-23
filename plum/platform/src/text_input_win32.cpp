// SPDX-License-Identifier: MPL-2.0
// Windows (IMM32): GLFW knows nothing of input methods, so the system draws what is
// composed in a window of its own. A message hook reports compositions, keeps the keys the
// input method uses from GLFW, and opens the candidate list at the caret.
#include "text_input.hpp"

#include <map>
#include <string>
#include <utility>

#include "win32_window.hpp"

#include <imm.h>

namespace plum::detail {
namespace {

struct WindowState {
  std::vector<InputEvent>* events{nullptr};
  MessageHookId hook{0};
  std::optional<TextInputArea> area;
  std::optional<bool> on;  // unset: as the system has it
  bool composing{false};
};

std::map<HWND, WindowState>& windows() {
  static std::map<HWND, WindowState> states;
  return states;
}

// The window's input context while in scope.
class Context {
 public:
  explicit Context(HWND window) : window_(window), context_(ImmGetContext(window)) {}
  ~Context() {
    if (context_ != nullptr) {
      ImmReleaseContext(window_, context_);
    }
  }
  Context(const Context&) = delete;
  Context& operator=(const Context&) = delete;
  [[nodiscard]] HIMC get() const { return context_; }

  [[nodiscard]] std::u16string text(DWORD which) const {
    static_assert(sizeof(wchar_t) == sizeof(char16_t));
    const LONG bytes = ImmGetCompositionStringW(context_, which, nullptr, 0);
    if (bytes <= 0) {
      return {};
    }
    std::u16string text(static_cast<std::size_t>(bytes) / sizeof(char16_t), u'\0');
    ImmGetCompositionStringW(context_, which, text.data(), static_cast<DWORD>(bytes));
    return text;
  }
  // The clause of what is composed that is being converted (one attribute byte per unit).
  [[nodiscard]] Utf16Range clause() const {
    const LONG bytes = ImmGetCompositionStringW(context_, GCS_COMPATTR, nullptr, 0);
    if (bytes <= 0) {
      return {};
    }
    std::string attributes(static_cast<std::size_t>(bytes), '\0');
    ImmGetCompositionStringW(context_, GCS_COMPATTR, attributes.data(), static_cast<DWORD>(bytes));
    return targetClause(attributes);
  }

 private:
  HWND window_;
  HIMC context_;
};

void placeCandidates(HWND window, const WindowState& state) {
  const Context context{window};
  if (context.get() == nullptr || !state.area) {
    return;
  }
  const glm::ivec2 low{state.area->position};
  const glm::ivec2 high{state.area->position + state.area->size};
  // Below the caret, and never over its line.
  CANDIDATEFORM candidates{};
  candidates.dwStyle = CFS_EXCLUDE;
  candidates.ptCurrentPos = {low.x, high.y};
  candidates.rcArea = {low.x, low.y, high.x, high.y};
  ImmSetCandidateWindow(context.get(), &candidates);
  COMPOSITIONFORM composition{};
  composition.dwStyle = CFS_POINT;
  composition.ptCurrentPos = {low.x, low.y};
  ImmSetCompositionWindow(context.get(), &composition);
}

void endComposition(WindowState& state) {
  if (state.composing) {
    state.composing = false;
    state.events->emplace_back(CompositionEvent{});
  }
}

void onComposition(HWND window, WindowState& state, LPARAM changed) {
  const Context context{window};
  if (context.get() == nullptr) {
    return;
  }
  if ((changed & GCS_RESULTSTR) != 0) {  // accepted (Korean: the next syllable may follow below)
    endComposition(state);
    eachCodepoint(context.text(GCS_RESULTSTR), [&state](char32_t c) { state.events->emplace_back(TextEvent{c}); });
  }
  // Moving between clauses may change the attributes and the caret only.
  const bool sameText = (changed & GCS_RESULTSTR) == 0 && (changed & (GCS_COMPATTR | GCS_CURSORPOS)) != 0;
  if ((changed & GCS_COMPSTR) != 0 || sameText) {
    const std::u16string text = context.text(GCS_COMPSTR);
    if (text.empty()) {
      endComposition(state);
      return;
    }
    const LONG caret = ImmGetCompositionStringW(context.get(), GCS_CURSORPOS, nullptr, 0);
    state.composing = true;
    state.events->emplace_back(compositionEvent(
        text, caret >= 0 ? static_cast<std::size_t>(caret & 0xFFFF) : text.size(), context.clause()));
  } else if (changed == 0) {
    endComposition(state);  // canceled
  }
}

std::optional<LRESULT> onMessage(HWND window, UINT message, WPARAM wParam, LPARAM& lParam) {
  const auto found = windows().find(window);
  if (found == windows().end()) {
    return std::nullopt;
  }
  WindowState& state = found->second;
  switch (message) {
    case WM_IME_SETCONTEXT:
      lParam &= ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW);  // the text field shows it
      break;
    case WM_IME_STARTCOMPOSITION:
      placeCandidates(window, state);
      return 0;
    case WM_IME_COMPOSITION:
      // Not passed on: the system would send the accepted text again as characters.
      onComposition(window, state, lParam);
      return 0;
    case WM_IME_ENDCOMPOSITION:
      endComposition(state);
      return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
      if (wParam == VK_PROCESSKEY) {
        return 0;  // the input method's (GLFW would report it by its scan code)
      }
      break;
    default: break;
  }
  return std::nullopt;
}

}  // namespace

void prepareTextInput() {}

void connectTextInput(GLFWwindow* window, std::vector<InputEvent>* events) {
  const HWND handle = glfwGetWin32Window(window);
  WindowState& state = windows()[handle];
  state.events = events;
  state.hook = addMessageHook(handle, onMessage);
}

void disconnectTextInput(GLFWwindow* window) {
  const HWND handle = glfwGetWin32Window(window);
  if (const auto found = windows().find(handle); found != windows().end()) {
    removeMessageHook(handle, found->second.hook);
    windows().erase(found);
  }
}

void setTextInput(GLFWwindow* window, const std::optional<TextInputArea>& area) {
  const HWND handle = glfwGetWin32Window(window);
  const auto found = windows().find(handle);
  if (found == windows().end()) {
    return;
  }
  WindowState& state = found->second;
  if (state.on != area.has_value()) {
    if (!area) {
      cancelComposition(window);
    }
    ImmAssociateContextEx(handle, nullptr, area ? IACE_DEFAULT : 0);
    state.on = area.has_value();
  }
  if (state.area != area) {
    state.area = area;
    placeCandidates(handle, state);
  }
}

void cancelComposition(GLFWwindow* window) {
  const HWND handle = glfwGetWin32Window(window);
  const auto found = windows().find(handle);
  if (found == windows().end() || !found->second.composing) {
    return;
  }
  found->second.composing = false;  // before the messages this sends: nobody is told
  const Context context{handle};
  if (context.get() != nullptr) {
    ImmNotifyIME(context.get(), NI_COMPOSITIONSTR, CPS_CANCEL, 0);
  }
}

}  // namespace plum::detail
