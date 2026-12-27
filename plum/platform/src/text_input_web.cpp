// SPDX-License-Identifier: MPL-2.0
// Browsers run input methods only in editable elements: while text is typed, a transparent
// <textarea> at the caret has the page's focus. What it composes is reported and it is
// emptied after every input. Keys and ordinary characters still come from GLFW, which
// listens on the window.
//
// Once a finger touched the page, the element is there for the keyboard on the screen, too:
// - Phones show it only for an element that gets the focus while a finger lifts, not a frame
//   later: the touchend listener asks what is there (setTextInputPicker()).
// - Many of their keyboards send no keys, only changes of the element's text. So that there is
//   something to delete, it always holds a few characters that nobody sees (`kept`); what became
//   of them and what stands behind them are the keys and the text.
// - Passwords are typed into an element of their own, for which keyboards neither learn nor
//   correct words. It is emptied at once, too, so there is nothing to save or to read.
// - The keyboard covers the canvas, which keeps its size and is moved up instead (`lift`) as far as
//   the caret needs it.
#include "text_input.hpp"

#include <memory>
#include <utility>

#include <emscripten/emscripten.h>

namespace {

plum::CompositionEvent composed;  // being put together by the three calls below
std::weak_ptr<const plum::TextInputPicker> textPicker;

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
// A key that arrived only as what it does.
EMSCRIPTEN_KEEPALIVE void plum_text_key(void* events, bool enter) {
  const plum::Key key = enter ? plum::Key::Enter : plum::Key::Backspace;
  for (const plum::KeyAction action : {plum::KeyAction::Press, plum::KeyAction::Release}) {
    eventsOf(events).emplace_back(plum::KeyEvent{.key = key, .action = action, .modifiers = {}, .place = key});
  }
}
// The TextInputKind at a point of the canvas.
EMSCRIPTEN_KEEPALIVE int plum_text_input_at(float x, float y) {
  const std::shared_ptr<const plum::TextInputPicker> picker = textPicker.lock();
  return picker != nullptr ? static_cast<int>((*picker)({x, y})) : 0;
}
}

// clang-format off: it takes the scripts for C++
EM_JS(void, plum_text_input_prepare, (), {
  const state = {
    events: 0, element: null, text: null, password: null, on: false, composing: false, dropped: false, keypress: false,
    // For fingers:
    touch: false,      // the last pointer was one
    down: false,       // it is on the page
    start: null,       // where it came down on the canvas, while it may be a tap
    key: 0,            // the key GLFW was told of in this task
    kept: String(),    // what the element always holds
    caret: null,       // its top and bottom in the canvas
    dismissed: false,  // the user closed the keyboard: not opened again before a tap
    leaving: false,    // the focus is taken from the element by us
    lift: 0,
    size: { width: 0, height: 0 }, heldUntil: 0,
  };
  Module['plumTextInput'] = state;

  state.empty = (element) => {
    state.kept = state.touch ? String.fromCharCode(0x200B, 0x200B) : String();
    element.value = state.kept;
    if (state.touch && document.activeElement === element) {
      element.setSelectionRange(state.kept.length, state.kept.length);
    }
  };
  state.blur = () => {
    state.leaving = true;
    state.element.blur();
    state.leaving = false;
  };
  state.focus = () => {
    state.dismissed = false;
    state.empty(state.element);
    state.element.focus({ preventScroll: true });
  };
  // The element of a password field or of any other.
  state.choose = (password) => {
    if (password && !state.password) {
      state.password = state.make('input', 'plum-password-input');
    }
    state.element = password ? state.password : state.text;
  };

  // How far the canvas is moved up, so that the caret is in the part of the page that shows.
  // Not under a finger: its place in the canvas would change.
  state.show = () => {
    if (state.down) {
      return;
    }
    const view = window.visualViewport;
    const canvas = Module['canvas'];
    let lift = 0;
    if (state.touch && state.on && view) {
      const top = view.offsetTop;
      const bottom = top + view.height;
      const least = state.caret.bottom + 12 - bottom;
      const most = state.caret.top - 12 - top;
      lift = Math.min(Math.max(state.lift, least), most);
      lift = Math.round(Math.max(Math.min(lift, canvas.clientHeight - bottom), -top, 0));
    }
    if (lift !== state.lift) {
      state.lift = lift;
      const copy = document.querySelector('[data-engine-node="0"]');  // for screen readers
      for (const moved of [canvas, copy]) {
        if (moved) {
          moved.style.transform = lift ? 'translateY(' + -lift + 'px)' : String();
        }
      }
    }
    state.place();
  };
  state.place = () => {
    if (state.on) {
      state.element.style.top = state.caret.top - state.lift + 'px';
    }
  };
  // The page's height for the canvas: while the keyboard may be there (also while it goes), the
  // one it had before.
  state.heldHeight = (width, height) => {
    const size = state.size;
    const typing = state.touch && (state.on || performance.now() < state.heldUntil);
    if (!typing || width !== size.width || height > size.height) {
      size.width = width;
      size.height = height;
    }
    return size.height;
  };

  const onTouch = (names, listener) =>
    names.forEach((name) => window.addEventListener(name, listener, { capture: true, passive: true }));
  onTouch(['touchstart'], (event) => {
    if (!state.touch && window.visualViewport) {
      window.visualViewport.addEventListener('resize', state.show);
      window.visualViewport.addEventListener('scroll', state.show);
    }
    state.touch = true;
    state.down = true;
    const touch = event.touches[0];
    const box = Module['canvas'].getBoundingClientRect();
    state.start = event.touches.length === 1 ? { x: touch.clientX - box.left, y: touch.clientY - box.top } : null;
  });
  onTouch(['touchmove'], (event) => {
    const touch = event.touches[0];
    const box = Module['canvas'].getBoundingClientRect();
    // Further than a tap goes (kSlop in touch.cpp).
    if (state.start && Math.hypot(touch.clientX - box.left - state.start.x, touch.clientY - box.top - state.start.y) > 8) {
      state.start = null;
    }
  });
  onTouch(['touchend', 'touchcancel'], (event) => {
    const canvas = Module['canvas'];
    const at = event.type === 'touchend' ? state.start : null;
    state.start = null;
    state.down = event.touches.length > 0;
    state.show();
    const kind = at && state.text && event.target === canvas ? _plum_text_input_at(at.x, at.y) : 0;
    if (kind === 0) {
      return;
    }
    // What was composed stays in its field, which has it already: not reported once more.
    state.dropped = state.composing;
    const before = document.activeElement;
    state.choose(kind === 2);
    const element = state.element;
    const view = window.visualViewport;
    const shown = view && canvas.clientHeight - view.height * view.scale > 100;
    if (before === element && !shown) {
      state.blur();  // it was closed, and getting the focus again opens it
    }
    if (before !== element || !shown) {
      element.style.left = at.x + 'px';
      element.style.top = at.y - state.lift + 'px';
      state.focus();
      state.composing = false;
    }
    state.dropped = false;
    // The next frames give the field the focus, or something kept the tap from it.
    let left = 10;
    const check = () => {
      if (!state.on && document.activeElement === element) {
        --left > 0 ? requestAnimationFrame(check) : state.blur();
      }
    };
    check();
  });
  window.addEventListener('mousedown', () => { state.touch = false; }, true);

  // Before GLFW's own listener (same target and phase: in the order they were added), so it
  // never sees the keys an input method uses. 229: "processed by an input method".
  window.addEventListener('keydown', (event) => {
    if (state.on && (event.isComposing || event.keyCode === 229)) {
      event.stopImmediatePropagation();
    } else if (state.touch) {
      state.key = event.keyCode;
      setTimeout(() => { state.key = 0; });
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
  const type = (text) => {
    for (const ch of text) {
      if (state.touch && ch.codePointAt(0) === 10) {
        _plum_text_key(state.events, 1);
      } else {
        _plum_text_typed(state.events, ch.codePointAt(0));
      }
    }
  };
  // How much of what the element always holds is still there.
  const untouched = (element) => {
    let same = 0;
    while (same < state.kept.length && element.value[same] === state.kept[same]) {
      ++same;
    }
    return same;
  };
  const report = (element) => {
    let at = untouched(element);
    for (const ch of element.value.slice(at)) {
      at += ch.length;
      _plum_text_compose(ch.codePointAt(0), at <= element.selectionStart ? 1 : 0, at <= element.selectionEnd ? 1 : 0);
    }
    _plum_text_composed(state.events);
  };
  state.make = (tag, id) => {
    const element = document.createElement(tag);
    element.id = id;
    element.tabIndex = -1;
    element.spellcheck = false;
    for (const name of ['autocomplete', 'autocorrect', 'autocapitalize']) {
      element.setAttribute(name, 'off');
    }
    const password = tag === 'input';
    if (password) {
      element.type = 'password';
      // Password managers: nothing to fill in or to save here.
      for (const name of ['data-1p-ignore', 'data-lpignore', 'data-bwignore']) {
        element.setAttribute(name, 'true');
      }
    } else {
      element.wrap = 'off';
    }
    // Below 16 pixels phones zoom the page to what gets the focus.
    element.style.cssText = 'position:fixed;margin:0;padding:0;border:0;outline:0;resize:none;overflow:hidden;' +
                            'opacity:0;pointer-events:none;width:1px;height:1px;left:0;top:0;font-size:16px;';
    element.addEventListener('compositionstart', () => { state.composing = true; });
    element.addEventListener('compositionend', (event) => {
      state.composing = false;
      state.empty(element);
      if (!state.dropped) {
        _plum_text_composed(state.events);  // empty: it ended
        type(event.data || String());
      }
    });
    element.addEventListener('beforeinput', (event) => {
      if (state.touch && !state.composing && (event.inputType === 'insertLineBreak' || event.inputType === 'insertParagraph')) {
        event.preventDefault();
        if (state.key !== 13) {
          _plum_text_key(state.events, 1);
        }
      }
    });
    element.addEventListener('input', (event) => {
      if (state.composing) {
        if (!state.dropped && !password) {
          report(element);
        }
        return;
      }
      if (state.touch) {
        // Whatever the keyboard calls it (insertText, insertReplacementText, deleteWordBackward...).
        const same = untouched(element);
        for (let i = same; i < state.kept.length && state.key !== 8; ++i) {
          _plum_text_key(state.events, 0);
        }
        if (!state.keypress) {
          type(element.value.slice(same));
        }
      } else if (event.inputType === 'insertText' && event.data && !state.keypress) {
        // Emoji pickers, dictation. Some browsers report a composition's text once more after
        // its end.
        type(event.data);
      }
      state.empty(element);
    });
    element.addEventListener('blur', (event) => {
      // Not by us, nor for something else in the page or another tab: the keyboard's own button.
      if (state.touch && state.on && !state.leaving && !event.relatedTarget && document.hasFocus()) {
        state.dismissed = true;
      }
    });
    document.body.appendChild(element);
    return element;
  };
  state.text = state.element = state.make('textarea', 'plum-text-input');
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
  for (const element of [state.text, state.password]) {
    if (element) {
      element.remove();
    }
  }
  state.element = state.text = state.password = null;
});

EM_JS(void, plum_text_input_cancel, (), {
  const state = Module['plumTextInput'];
  if (state.element && state.composing) {
    state.dropped = true;  // leaving the element ends the composition: not reported
    state.blur();
    state.composing = false;
    state.dropped = false;
    state.empty(state.element);
    if (state.on) {
      state.element.focus({ preventScroll: true });
    }
  }
});

EM_JS(void, plum_text_input_set, (bool on, bool password, float x, float y, float height), {
  const state = Module['plumTextInput'];
  if (!state.element) {
    return;
  }
  // Only a keyboard on the screen needs the element of a password.
  if (password && !state.touch && !(state.on && state.element === state.password)) {
    return;
  }
  if (!on) {
    if (state.on && Boolean(password) !== (state.element === state.password)) {  // it arrives as a number
      return;  // the other kind is on already
    }
    if (state.on && state.touch) {
      state.heldUntil = performance.now() + 1000;
    }
    state.on = false;
    state.dismissed = false;
    if (document.activeElement === state.element) {
      state.blur();
    }
    state.show();
    return;
  }
  state.choose(password);
  const element = state.element;
  state.on = true;
  state.caret = { top: y, bottom: y + height };
  element.style.left = x + 'px';
  element.style.height = Math.max(height, 1) + 'px';
  element.style.fontSize = Math.max(height * 0.8, state.touch ? 16 : 1) + 'px';
  state.place();
  state.show();
  // Taken from the canvas, the page itself and the accessibility copy of the UI, but not
  // from other controls of a page the canvas is part of.
  const active = document.activeElement;
  if (active !== element && !state.dismissed &&
      (!active || active === document.body || active === Module['canvas'] || active === state.text || active === state.password ||
       active.dataset.engineNode !== undefined)) {
    state.focus();
  }
});
// clang-format on

namespace plum::detail {

void prepareTextInput() { plum_text_input_prepare(); }
void connectTextInput(GLFWwindow* /*window*/, std::vector<InputEvent>* events) { plum_text_input_connect(events); }
void disconnectTextInput(GLFWwindow* /*window*/) { plum_text_input_disconnect(); }
void setTextInput(GLFWwindow* window, const std::optional<TextInputArea>& area) {
  if (!area) {
    cancelComposition(window);
  }
  const TextInputArea at = area.value_or(TextInputArea{});
  plum_text_input_set(area.has_value(), false, at.position.x, at.position.y, at.size.y);
}
void setPasswordInput(const std::optional<TextInputArea>& area) {
  const TextInputArea at = area.value_or(TextInputArea{});
  plum_text_input_set(area.has_value(), true, at.position.x, at.position.y, at.size.y);
}
void setTextInputPicker(std::weak_ptr<const TextInputPicker> picker) {
  if (textPicker.expired()) {
    textPicker = std::move(picker);
  }
}
void cancelComposition(GLFWwindow* /*window*/) { plum_text_input_cancel(); }

}  // namespace plum::detail
