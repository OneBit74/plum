// SPDX-License-Identifier: MPL-2.0
// macOS: GLFW's content view is an NSTextInputClient, but it keeps what is composed to
// itself, puts the candidate list at the view's corner and reports the keys the input
// method uses. Its methods are replaced here, once for the class, by ones that report and
// then call GLFW's. Plain C++ through the Objective-C runtime, as in glfw_native.cpp.
#include "text_input.hpp"

#include <map>
#include <string>
#include <utility>

#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>

namespace plum::detail {
namespace {

struct Range {  // NSRange
  unsigned long location;
  unsigned long length;
};

struct ViewState {
  std::vector<InputEvent>* events{nullptr};
  std::optional<TextInputArea> area;
  bool off{false};           // plain characters; false until told otherwise: GLFW's behavior
  std::u16string marked;     // what is being composed
  std::size_t caret{0};      // in `marked`
  bool passedOn{false};      // the input method left the current key to the program
};

std::map<id, ViewState>& views() {
  static std::map<id, ViewState> states;
  return states;
}
ViewState* stateOf(id view) {
  const auto found = views().find(view);
  return found != views().end() ? &found->second : nullptr;
}

template <typename Result = void, typename... Args>
Result send(id object, const char* selector, Args... args) {
  return reinterpret_cast<Result (*)(id, SEL, Args...)>(objc_msgSend)(object, sel_registerName(selector), args...);
}
CGRect sendRect(id object, const char* selector, CGRect rect) {
#if defined(__x86_64__)
  return reinterpret_cast<CGRect (*)(id, SEL, CGRect)>(objc_msgSend_stret)(object, sel_registerName(selector), rect);
#else
  return send<CGRect>(object, selector, rect);
#endif
}
CGRect toWindowBase(id view, CGRect rect) {  // [view convertRect:rect toView:nil]
#if defined(__x86_64__)
  return reinterpret_cast<CGRect (*)(id, SEL, CGRect, id)>(objc_msgSend_stret)(
      view, sel_registerName("convertRect:toView:"), rect, nullptr);
#else
  return send<CGRect>(view, "convertRect:toView:", rect, static_cast<id>(nullptr));
#endif
}

// An NSString or NSAttributedString.
std::u16string textOf(id string) {
  if (string == nullptr) {
    return {};
  }
  if (send<signed char>(string, "isKindOfClass:", objc_getClass("NSAttributedString")) != 0) {
    string = send<id>(string, "string");
  }
  std::u16string text(send<unsigned long>(string, "length"), u'\0');
  send(string, "getCharacters:range:", text.data(), Range{0, text.size()});
  return text;
}

// The clause being converted: input methods underline it thicker than the rest, or select it.
Utf16Range clauseOf(id string, Range selected, std::size_t size) {
  if (string != nullptr && send<signed char>(string, "isKindOfClass:", objc_getClass("NSAttributedString")) != 0) {
    const id underline = send<id>(reinterpret_cast<id>(objc_getClass("NSString")), "stringWithUTF8String:",
                                  static_cast<const char*>("NSUnderline"));  // NSUnderlineStyleAttributeName
    Utf16Range clause;
    for (std::size_t at = 0; at < size;) {
      Range run{at, 1};
      const id style = send<id>(string, "attribute:atIndex:effectiveRange:", underline, static_cast<unsigned long>(at), &run);
      const std::size_t end = std::max<std::size_t>(run.location + run.length, at + 1);
      const bool thick = style != nullptr && (send<int>(style, "intValue") & 0xF) > 1;  // NSUnderlineStyleThick
      if (thick) {
        clause = {clause.end > 0 ? clause.start : at, end};
      } else if (clause.end > 0) {
        break;
      }
      at = end;
    }
    if (clause.end > 0) {
      return clause;
    }
  }
  const std::size_t start = std::min<std::size_t>(selected.location, size);
  return {start, start + std::min<std::size_t>(selected.length, size - start)};
}

// GLFW's methods, by what they are replaced with.
struct Originals {
  void (*keyDown)(id, SEL, id);
  void (*setMarkedText)(id, SEL, id, Range, Range);
  void (*unmarkText)(id, SEL);
  void (*insertText)(id, SEL, id, Range);
  Range (*markedRange)(id, SEL);
  Range (*selectedRange)(id, SEL);
  CGRect (*firstRect)(id, SEL, Range, Range*);
  void (*doCommand)(id, SEL, SEL);
  void (*interpretKeyEvents)(id, SEL, id);  // NSResponder's
  void (*updateLayer)(id, SEL);
};
Originals original;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

// Nothing is being composed any more, for the view and for whoever shows it.
void endComposition(id view, ViewState& state) {
  if (!state.marked.empty()) {
    state.marked.clear();
    state.caret = 0;
    state.events->emplace_back(CompositionEvent{});
  }
  original.unmarkText(view, sel_registerName("unmarkText"));
}

void type(ViewState& state, std::u16string_view text) {
  eachCodepoint(text, [&state](char32_t c) { state.events->emplace_back(TextEvent{c}); });
}

void keyDown(id self, SEL command, id event) {
  ViewState* state = stateOf(self);
  if (state == nullptr) {
    original.keyDown(self, command, event);
    return;
  }
  const std::size_t since = state->events->size();
  const bool before = !state->marked.empty();
  state->passedOn = false;
  original.keyDown(self, command, event);  // reports the key, then interpretKeyEvents:
  state = stateOf(self);
  if (state != nullptr && (before || !state->marked.empty())) {
    settleKeyPresses(*state->events, since, state->passedOn && state->marked.empty());
  }
}

void interpretKeyEvents(id self, SEL command, id events) {
  const ViewState* state = stateOf(self);
  if (state == nullptr || !state->off) {
    original.interpretKeyEvents(self, command, events);
    return;
  }
  // No input method: the characters as they are on the keys (GLFW drops control characters
  // and function keys).
  const id event = send<id>(events, "firstObject");
  constexpr unsigned long kNotFound = 0x7FFFFFFFFFFFFFFFUL;  // NSNotFound
  original.insertText(self, sel_registerName("insertText:replacementRange:"), send<id>(event, "characters"),
                      Range{kNotFound, 0});
}

void setMarkedText(id self, SEL command, id string, Range selected, Range replacement) {
  original.setMarkedText(self, command, string, selected, replacement);
  ViewState* state = stateOf(self);
  if (state == nullptr) {
    return;
  }
  std::u16string text = textOf(string);
  if (text.empty() && state->marked.empty()) {
    return;
  }
  state->marked = std::move(text);
  state->caret = std::min<std::size_t>(selected.location, state->marked.size());
  state->caret += std::min<std::size_t>(selected.length, state->marked.size() - state->caret);
  state->events->emplace_back(
      compositionEvent(state->marked, state->caret, clauseOf(string, selected, state->marked.size())));
}

// The system takes what is composed as it is (the window lost the keyboard...).
void unmarkText(id self, SEL command) {
  ViewState* state = stateOf(self);
  if (state == nullptr || state->marked.empty()) {
    original.unmarkText(self, command);
    return;
  }
  const std::u16string text = state->marked;
  endComposition(self, *state);
  type(*state, text);
}

void insertText(id self, SEL command, id string, Range replacement) {
  ViewState* state = stateOf(self);
  if (state == nullptr || state->marked.empty()) {
    original.insertText(self, command, string, replacement);
    return;
  }
  const std::u16string text = textOf(string);
  endComposition(self, *state);  // GLFW's insertText: leaves it marked
  type(*state, text);
}

void doCommand(id self, SEL command, SEL selector) {
  if (ViewState* state = stateOf(self)) {
    state->passedOn = true;
  }
  original.doCommand(self, command, selector);
}

Range markedRange(id self, SEL command) {
  const ViewState* state = stateOf(self);
  return state != nullptr && !state->marked.empty() ? Range{0, state->marked.size()}
                                                    : original.markedRange(self, command);
}
Range selectedRange(id self, SEL command) {
  const ViewState* state = stateOf(self);
  return state != nullptr && !state->marked.empty() ? Range{state->caret, 0} : original.selectedRange(self, command);
}

// Where the candidate list goes: at the caret, in screen coordinates (y up).
CGRect firstRect(id self, SEL command, Range range, Range* actual) {
  const ViewState* state = stateOf(self);
  if (state == nullptr || !state->area) {
    return original.firstRect(self, command, range, actual);
  }
  const TextInputArea& area = *state->area;
#if defined(__x86_64__)
  const CGRect bounds =
      reinterpret_cast<CGRect (*)(id, SEL)>(objc_msgSend_stret)(self, sel_registerName("bounds"));
#else
  const CGRect bounds = send<CGRect>(self, "bounds");
#endif
  const CGRect inView = CGRectMake(area.position.x, bounds.size.height - area.position.y - area.size.y, area.size.x,
                                   area.size.y);
  return sendRect(send<id>(self, "window"), "convertRectToScreen:", toWindowBase(self, inView));
}

// AppKit may keep a view after its window was closed and draw it once more. GLFW's method then
// calls the callback of a window that is freed: a crash. Such a view has nothing to update.
void updateLayer(id self, SEL command) {
  if (stateOf(self) != nullptr) {
    original.updateLayer(self, command);
  }
}

// The Edit menu's commands (system_menu_cocoa.cpp) are the keys the menu took: the window gets
// them as if it had been pressed.
template <Key key, bool shift>
void editCommand(id self, SEL /*command*/, id /*sender*/) {
  if (const ViewState* state = stateOf(self)) {
    for (const KeyAction action : {KeyAction::Press, KeyAction::Release}) {
      state->events->emplace_back(KeyEvent{.key = key, .action = action, .modifiers = {.shift = shift, .super = true}, .place = key});
    }
    glfwPostEmptyEvent();
  }
}
void addEditCommands(Class type) {
  const auto add = [type](const char* selector, void (*command)(id, SEL, id)) {
    class_addMethod(type, sel_registerName(selector), reinterpret_cast<IMP>(command), "v@:@");
  };
  add("undo:", editCommand<Key::Z, false>);
  add("redo:", editCommand<Key::Z, true>);
  add("cut:", editCommand<Key::X, false>);
  add("copy:", editCommand<Key::C, false>);
  add("paste:", editCommand<Key::V, false>);
  add("selectAll:", editCommand<Key::A, false>);
}

template <typename F>
void replace(Class type, const char* selector, F* with, F*& before) {
  const SEL name = sel_registerName(selector);
  const Method method = class_getInstanceMethod(type, name);
  before = reinterpret_cast<F*>(method_getImplementation(method));
  // Added to the class where only its superclass has it, so other views keep theirs.
  if (!class_addMethod(type, name, reinterpret_cast<IMP>(with), method_getTypeEncoding(method))) {
    method_setImplementation(method, reinterpret_cast<IMP>(with));
  }
}

void replaceMethods(Class type) {
  static bool done = false;
  if (std::exchange(done, true)) {
    return;
  }
  replace(type, "keyDown:", keyDown, original.keyDown);
  replace(type, "interpretKeyEvents:", interpretKeyEvents, original.interpretKeyEvents);
  replace(type, "setMarkedText:selectedRange:replacementRange:", setMarkedText, original.setMarkedText);
  replace(type, "unmarkText", unmarkText, original.unmarkText);
  replace(type, "insertText:replacementRange:", insertText, original.insertText);
  replace(type, "doCommandBySelector:", doCommand, original.doCommand);
  replace(type, "markedRange", markedRange, original.markedRange);
  replace(type, "selectedRange", selectedRange, original.selectedRange);
  replace(type, "updateLayer", updateLayer, original.updateLayer);
  replace(type, "firstRectForCharacterRange:actualRange:", firstRect, original.firstRect);
  addEditCommands(type);
}

id viewOf(GLFWwindow* window) { return static_cast<id>(glfwGetCocoaView(window)); }

}  // namespace

void prepareTextInput() {}

void connectTextInput(GLFWwindow* window, std::vector<InputEvent>* events) {
  const id view = viewOf(window);
  replaceMethods(object_getClass(view));
  views()[view].events = events;
}

void disconnectTextInput(GLFWwindow* window) { views().erase(viewOf(window)); }

void setTextInput(GLFWwindow* window, const std::optional<TextInputArea>& area) {
  const id view = viewOf(window);
  ViewState* state = stateOf(view);
  if (state == nullptr) {
    return;
  }
  if (!area) {
    cancelComposition(window);
  }
  const bool moved = area && state->area != area;
  state->off = !area;
  state->area = area;
  if (moved) {
    send(send<id>(view, "inputContext"), "invalidateCharacterCoordinates");
  }
}

void cancelComposition(GLFWwindow* window) {
  const id view = viewOf(window);
  ViewState* state = stateOf(view);
  if (state == nullptr || state->marked.empty()) {
    return;
  }
  state->marked.clear();
  state->caret = 0;
  original.unmarkText(view, sel_registerName("unmarkText"));
  send(send<id>(view, "inputContext"), "discardMarkedText");
}

}  // namespace plum::detail
