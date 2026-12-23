// SPDX-License-Identifier: MPL-2.0
// Browsers run input methods only in editable elements: while text is typed, a transparent
// <textarea> at the caret has the page's focus. What it composes is reported and it is
// emptied after every input. Keys and ordinary characters still come from GLFW, which
// listens on the window.
#include "text_input.hpp"

#include <utility>

#include <emscripten/emscripten.h>

namespace {

plum::CompositionEvent composed;  // being put together by the three calls below

std::vector<plum::InputEvent>& eventsOf(void* events) { return *static_cast<std::vector<plum::InputEvent>*>(events); }

}  // namespace

extern "C" {
EMSCRIPTEN_KEEPALIVE void plum_text_typed(void* events, unsigned int codepoint) {
  eventsOf(events).emplace_back(plum::TextEvent{static_cast<char32_t>(codepoint)});
}
// A composition: its characters one by one, then the event. Of the browser's selection each
// is `before` the start, or before the end (`selected`): the caret is there, and what is
// selected is the clause being converted.
EMSCRIPTEN_KEEPALIVE void plum_text_compose(unsigned int codepoint, int before, int selected) {
  plum::detail::appendUtf8(composed.text, static_cast<char32_t>(codepoint));
  if (before != 0) {
    composed.clauseStart = composed.text.size();
  }
  if (before != 0 || selected != 0) {
    composed.caret = composed.clauseEnd = composed.text.size();
  }
}
EMSCRIPTEN_KEEPALIVE void plum_text_composed(void* events) {
  eventsOf(events).emplace_back(std::exchange(composed, {}));
}
}

EM_JS(void, plum_text_input_prepare, (), {
  const state = { events: 0, element: null, on: false, composing: false, dropped: false, keypress: false };
  Module['plumTextInput'] = state;
  // Before GLFW's own listener (same target and phase: in the order they were added), so it
  // never sees the keys an input method uses. 229: "processed by an input method".
  window.addEventListener('keydown', (event) => {
    if (state.on && (event.isComposing || event.keyCode === 229)) {
      event.stopImmediatePropagation();
    }
  }, true);
  // GLFW reports these characters; what arrives in the element without one is ours to report.
  // The element's input event follows in the same task, before any timer.
  window.addEventListener('keypress', () => {
    state.keypress = true;
    setTimeout(() => { state.keypress = false; });
  }, true);
});

EM_JS(void, plum_text_input_connect, (void* events), {
  const state = Module['plumTextInput'];
  state.events = events;
  const element = document.createElement('textarea');
  element.id = 'plum-text-input';
  element.tabIndex = -1;
  element.wrap = 'off';
  element.spellcheck = false;
  for (const name of ['autocomplete', 'autocorrect', 'autocapitalize']) {
    element.setAttribute(name, 'off');
  }
  element.style.cssText = 'position:fixed;margin:0;padding:0;border:0;outline:0;resize:none;overflow:hidden;' +
                          'opacity:0;pointer-events:none;width:1px;height:1px;left:0;top:0;';
  const type = (text) => {
    for (const ch of text) {
      _plum_text_typed(state.events, ch.codePointAt(0));
    }
  };
  const report = () => {
    let at = 0;
    for (const ch of element.value) {
      at += ch.length;
      _plum_text_compose(ch.codePointAt(0), at <= element.selectionStart ? 1 : 0, at <= element.selectionEnd ? 1 : 0);
    }
    _plum_text_composed(state.events);
  };
  element.addEventListener('compositionstart', () => { state.composing = true; });
  element.addEventListener('compositionend', (event) => {
    state.composing = false;
    element.value = String();
    if (!state.dropped) {
      _plum_text_composed(state.events);  // empty: it ended
      type(event.data || String());
    }
  });
  element.addEventListener('input', (event) => {
    if (state.composing) {
      if (!state.dropped) {
        report();
      }
      return;
    }
    // Emoji pickers, dictation, on-screen keyboards. Some browsers report a composition's
    // text once more after its end.
    if (event.inputType === 'insertText' && event.data && !state.keypress) {
      type(event.data);
    }
    element.value = String();
  });
  document.body.appendChild(element);
  state.element = element;
  // A press on the canvas would take the page's focus, which ends a composition.
  const canvas = Module['canvas'];
  if (canvas) {
    canvas.addEventListener('mousedown', (event) => {
      if (state.on) {
        event.preventDefault();
      }
    }, true);
  }
});

EM_JS(void, plum_text_input_disconnect, (), {
  const state = Module['plumTextInput'];
  state.on = false;
  if (state.element) {
    state.element.remove();
    state.element = null;
  }
});

EM_JS(void, plum_text_input_cancel, (), {
  const state = Module['plumTextInput'];
  if (state.element && state.composing) {
    state.dropped = true;  // leaving the element ends the composition: not reported
    state.element.blur();
    state.element.value = String();
    state.composing = false;
    state.dropped = false;
    if (state.on) {
      state.element.focus({ preventScroll: true });
    }
  }
});

EM_JS(void, plum_text_input_set, (bool on, float x, float y, float height), {
  const state = Module['plumTextInput'];
  const element = state.element;
  if (!element) {
    return;
  }
  state.on = on;
  if (!on) {
    if (document.activeElement === element) {
      element.blur();
    }
    return;
  }
  element.style.left = x + 'px';
  element.style.top = y + 'px';
  element.style.height = Math.max(height, 1) + 'px';
  element.style.fontSize = Math.max(height * 0.8, 1) + 'px';
  // Taken from the canvas, the page itself and the accessibility copy of the UI, but not
  // from other controls of a page the canvas is part of.
  const active = document.activeElement;
  if (active !== element && (!active || active === document.body || active === Module['canvas'] ||
                             active.dataset.engineNode !== undefined)) {
    element.focus({ preventScroll: true });
  }
});

namespace plum::detail {

void prepareTextInput() { plum_text_input_prepare(); }
void connectTextInput(GLFWwindow* /*window*/, std::vector<InputEvent>* events) { plum_text_input_connect(events); }
void disconnectTextInput(GLFWwindow* /*window*/) { plum_text_input_disconnect(); }
void setTextInput(GLFWwindow* window, const std::optional<TextInputArea>& area) {
  if (!area) {
    cancelComposition(window);
  }
  const TextInputArea at = area.value_or(TextInputArea{});
  plum_text_input_set(area.has_value(), at.position.x, at.position.y, at.size.y);
}
void cancelComposition(GLFWwindow* /*window*/) { plum_text_input_cancel(); }

}  // namespace plum::detail
