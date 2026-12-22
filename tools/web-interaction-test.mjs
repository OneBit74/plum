// Drives the web sandbox in headless Chromium in real time over the DevTools protocol and
// checks what the engine reports on the console ("sandbox: ..." lines, see
// sandbox/sandbox.hpp): clicks (including one shorter than a frame), typing into a text
// field, reordering list rows by drag and drop, and dragging the layout panel. Fails on
// uncaught page errors. Synthetic DOM events with --virtual-time-budget do not work for
// this: the page renders no frames between them, so frame-polled input never sees them.
//
//   node tools/web-interaction-test.mjs <devtools-port> <page-url> <screenshot.png>
// (tools/web-interaction-test.sh starts the server and Chromium.)
import fs from 'node:fs';

const [port, url, screenshot] = process.argv.slice(2);
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

let targets = null;
for (let i = 0; i < 100 && !targets; ++i) {
  try {
    targets = await (await fetch(`http://127.0.0.1:${port}/json`)).json();
  } catch {
    await sleep(200);
  }
}
const page = targets?.find((t) => t.type === 'page');
if (!page) {
  console.error('FAIL: no browser page to drive');
  process.exit(1);
}
const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise((resolve, reject) => {
  ws.addEventListener('open', resolve);
  ws.addEventListener('error', reject);
});

const lines = [];
const errors = [];
let nextId = 0;
const pending = new Map();
ws.addEventListener('message', (message) => {
  const msg = JSON.parse(message.data);
  if (msg.id && pending.has(msg.id)) {
    pending.get(msg.id)(msg);
    pending.delete(msg.id);
  } else if (msg.method === 'Runtime.consoleAPICalled') {
    const text = msg.params.args.map((a) => a.value ?? a.description ?? '').join(' ');
    lines.push(text);
    console.log(`console: ${text}`);
    if (/uncaught|RuntimeError|Aborted/i.test(text)) {
      errors.push(text);
    }
  } else if (msg.method === 'Runtime.exceptionThrown') {
    const d = msg.params.exceptionDetails;
    errors.push(d.exception?.description ?? d.text);
    console.log(`exception: ${errors.at(-1)}`);
  }
});
const send = (method, params = {}) =>
  new Promise((resolve) => {
    const id = ++nextId;
    pending.set(id, resolve);
    ws.send(JSON.stringify({ id, method, params }));
  });

// Waits until an element matching `selector` is in the page (the hidden accessibility copy
// of the UI). A popup's element appears in the frame that builds it, and focus requests
// are applied before the next frame's keys, so keys sent after this reach the popup; keys
// sent in the frame that opens it still went to the old focus (slow SwiftShader frames).
async function expectElement(selector, what, timeoutMs = 10000) {
  const deadline = Date.now() + timeoutMs;
  for (;;) {
    const { result } = await send('Runtime.evaluate', {
      expression: `document.querySelector(${JSON.stringify(selector)}) !== null`,
      returnByValue: true,
    });
    if (result?.result?.value === true) {
      return;
    }
    if (errors.length > 0 || Date.now() > deadline) {
      throw new Error(`${what}: no element matching ${selector}`);
    }
    await sleep(50);
  }
}

// Waits until a console line matches; returns the match.
async function expectLine(pattern, what, timeoutMs = 10000) {
  const deadline = Date.now() + timeoutMs;
  for (;;) {
    for (const line of lines) {
      const match = line.match(pattern);
      if (match) {
        lines.splice(lines.indexOf(line), 1);
        return match;
      }
    }
    if (errors.length > 0 || Date.now() > deadline) {
      throw new Error(`${what}: no console line matching ${pattern}`);
    }
    await sleep(50);
  }
}

// Input. Frames are ~16 ms; the pauses let the engine see each step.
let buttons = 0;
const mouse = (type, x, y) =>
  send('Input.dispatchMouseEvent', {
    type, x, y, buttons, clickCount: 1,
    button: type === 'mouseMoved' && buttons === 0 ? 'none' : 'left',
  });
async function move(x, y) { await mouse('mouseMoved', x, y); await sleep(60); }
async function down(x, y) { buttons = 1; await mouse('mousePressed', x, y); await sleep(60); }
async function up(x, y) { buttons = 0; await mouse('mouseReleased', x, y); await sleep(60); }
async function click(x, y) { await move(x, y); await down(x, y); await up(x, y); }
// The wheel at (x, y): `deltaY` < 0 turns it away from the user (as a browser reports it).
// `modifiers`: the CDP bits of keys held (2: Ctrl), which must also be down as keys of
// their own (the page tracks modifiers from their key events). The pointer moves there
// first: the page takes the pointer's position from moves, not from wheel events.
async function wheel(x, y, deltaY, modifiers = 0) {
  await move(x, y);
  await send('Input.dispatchMouseEvent', { type: 'mouseWheel', x, y, deltaX: 0, deltaY, modifiers, buttons: 0 });
  await sleep(120);
}
async function drag(from, to, steps = 6) {
  await move(from[0], from[1]);
  await down(from[0], from[1]);
  for (let i = 1; i <= steps; ++i) {
    await move(from[0] + ((to[0] - from[0]) * i) / steps, from[1] + ((to[1] - from[1]) * i) / steps);
  }
  await up(to[0], to[1]);
}
async function rightClick(x, y) {
  await move(x, y);
  await send('Input.dispatchMouseEvent', { type: 'mousePressed', x, y, button: 'right', buttons: 2, clickCount: 1 });
  await send('Input.dispatchMouseEvent', { type: 'mouseReleased', x, y, button: 'right', buttons: 0, clickCount: 1 });
  await sleep(100);
}
// Press and release back to back, before a frame can run in between.
async function tap(x, y) {
  buttons = 1;
  mouse('mousePressed', x, y);
  buttons = 0;
  await mouse('mouseReleased', x, y);
  await sleep(100);
}
async function key(keyName, code, vk, text) {
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: keyName, code, text, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: keyName, code, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk });
  await sleep(40);
}
// Shift+Tab: Shift is held as its own key, as a person presses it.
async function shiftTab() {
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Shift', code: 'ShiftLeft', windowsVirtualKeyCode: 16, nativeVirtualKeyCode: 16, modifiers: 8 });
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Tab', code: 'Tab', windowsVirtualKeyCode: 9, nativeVirtualKeyCode: 9, modifiers: 8 });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Tab', code: 'Tab', windowsVirtualKeyCode: 9, nativeVirtualKeyCode: 9, modifiers: 8 });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Shift', code: 'ShiftLeft', windowsVirtualKeyCode: 16, nativeVirtualKeyCode: 16 });
  await sleep(40);
}
// Ctrl+Shift+key, each held as its own key, as a person presses them.
async function ctrlShift(keyName, code, vk) {
  const event = (type, k, c, v, modifiers) =>
    send('Input.dispatchKeyEvent', { type, key: k, code: c, windowsVirtualKeyCode: v, nativeVirtualKeyCode: v, modifiers });
  await event('keyDown', 'Control', 'ControlLeft', 17, 2);
  await event('keyDown', 'Shift', 'ShiftLeft', 16, 10);
  await event('keyDown', keyName, code, vk, 10);
  await event('keyUp', keyName, code, vk, 10);
  await event('keyUp', 'Shift', 'ShiftLeft', 16, 2);
  await event('keyUp', 'Control', 'ControlLeft', 17, 0);
  await sleep(40);
}
async function type(text) {
  for (const ch of text) {
    await key(ch, `Key${ch.toUpperCase()}`, ch.toUpperCase().charCodeAt(0), ch);
  }
}

// The newest console line matching `pattern` (waits for one): for anchors reported again
// after they moved (a page laid out when its tab first shows).
async function latestLine(pattern, what) {
  let match = await expectLine(pattern, what);
  await sleep(300);  // a later report of the same frame or the next ones
  for (const line of [...lines]) {
    const later = line.match(pattern);
    if (later) {
      lines.splice(lines.indexOf(line), 1);
      match = later;
    }
  }
  return match;
}

// Clicks at `point` until a console line matches, for something that is still moving there.
// `again` runs before each further try and sets it moving once more.
async function clickUntil(pattern, what, point, again, attempts = 6) {
  for (let attempt = 1; ; ++attempt) {
    await sleep(600 * attempt);
    await click(...point);
    try {
      await expectLine(pattern, what, 1500);
      return;
    } catch (error) {
      if (attempt === attempts) {
        throw error;
      }
      console.log(`${what}: not yet after attempt ${attempt}, again`);
      await again();
    }
  }
}

const results = [];
async function step(name, body) {
  try {
    await body();
    results.push(`PASS ${name}`);
  } catch (error) {
    // What has the keyboard, as screen readers see it: a lost or extra Tab shows here.
    const focus = await send('Runtime.evaluate', {
      expression: "document.activeElement ? document.activeElement.outerHTML.slice(0, 200) : 'nothing'",
      returnByValue: true,
    });
    results.push(`FAIL ${name}: ${error.message} (focus: ${focus.result?.result?.value})`);
  }
}

await send('Runtime.enable');
await send('Page.enable');
await send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 720, deviceScaleFactor: 1, mobile: false });
await send('Page.navigate', { url });

const anchors = {};
await step('the sandbox starts and reports its controls', async () => {
  await expectLine(/renderer: bgfx backend/, 'bgfx start', 60000);
  for (const name of ['OK', 'panelHeader', 'NameField', 'row1', 'row3', 'QualityDropdown', 'AccentPicker',
                      'SoundCheckbox', 'VsyncToggle', 'ResetButton', 'CopiesField', 'WidgetTabs', 'GalleryStrip', 'GalleryTabs',
                      'MirrorButton', 'DevModeToggle', 'DetailRadio', 'UndoButton', 'RedoButton', 'GalleryZoomPad']) {
    const m = await expectLine(new RegExp(`sandbox: anchor ${name} (\\S+) (\\S+) (\\S+) (\\S+)`), `anchor ${name}`, 30000);
    anchors[name] = { x: +m[1], y: +m[2], w: +m[3], h: +m[4] };
  }
});

if (results.every((r) => r.startsWith('PASS'))) {
  const { OK, panelHeader, NameField, row1, row3, QualityDropdown, AccentPicker, SoundCheckbox, VsyncToggle,
          ResetButton, CopiesField, WidgetTabs, GalleryStrip, GalleryTabs, MirrorButton, DevModeToggle, DetailRadio, UndoButton,
          RedoButton, GalleryZoomPad } = anchors;
  await step('a click clicks', async () => {
    await click(OK.x, OK.y);
    await expectLine(/sandbox: OK clicked 1x/, 'click');
  });
  await step('a click shorter than a frame clicks', async () => {
    await tap(OK.x, OK.y);
    await expectLine(/sandbox: OK clicked 2x/, 'tap');
  });
  await step('typing into a text field and Enter submit it', async () => {
    await click(NameField.x, NameField.y);
    await type('hi');
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: Name submitted "hi"/, 'submit');
  });
  await step('text pasted into a text field arrives', async () => {
    await click(NameField.x, NameField.y);
    await send('Runtime.evaluate', {
      expression: `{
        const data = new DataTransfer();
        data.setData('text/plain', ' p\u00e4sted');
        document.activeElement.dispatchEvent(new ClipboardEvent('paste', { clipboardData: data, bubbles: true, cancelable: true }));
      }`,
    });
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: Name submitted "hi p\u00e4sted"/, 'submit');
  });
  await step('an input method composes in a text field and commits', async () => {
    // Under the pointer the caret's place: where a candidate list opens.
    const textarea = async (expression) =>
      (await send('Runtime.evaluate', { expression: `(() => { const el = document.getElementById('plum-text-input'); return ${expression}; })()`,
                                        returnByValue: true })).result?.result?.value;
    await click(NameField.x, NameField.y);
    if (!(await textarea('document.activeElement === el'))) {
      throw new Error('the text input element does not have the focus');
    }
    const before = await textarea('parseFloat(el.style.left)');
    await send('Input.imeSetComposition', { text: 'k', selectionStart: 1, selectionEnd: 1 });
    await send('Input.imeSetComposition', { text: '\u304b\u306a', selectionStart: 2, selectionEnd: 2 });
    await sleep(150);
    if (!((await textarea('parseFloat(el.style.left)')) > before)) {
      throw new Error('the caret did not move behind the composition');
    }
    // A key of the input method: not the field's (it would submit).
    await send('Input.dispatchKeyEvent', { type: 'rawKeyDown', key: 'Process', code: 'Enter', windowsVirtualKeyCode: 229, nativeVirtualKeyCode: 229 });
    await send('Input.insertText', { text: '\u4eee\u540d' });
    await sleep(100);
    await key('Enter', 'Enter', 13, '\r');
    const [, submitted] = await expectLine(/sandbox: Name submitted "(.*)"/, 'submit');
    if (submitted !== 'hi p\u00e4sted\u4eee\u540d') {
      throw new Error(`submitted "${submitted}"`);
    }
  });
  await step('text that arrives without keys is typed; a button takes the focus back', async () => {
    await click(NameField.x, NameField.y);
    await send('Input.insertText', { text: '\u{1f600}!' });  // an emoji picker
    await sleep(100);
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: Name submitted "hi p\u00e4sted\u4eee\u540d\u{1f600}!"/u, 'submit');
    await click(OK.x, OK.y);
    await expectLine(/sandbox: OK clicked 3x/, 'click');
    const { result } = await send('Runtime.evaluate', { expression: 'document.activeElement.id', returnByValue: true });
    if (result?.result?.value === 'plum-text-input') {
      throw new Error('the text input element kept the focus');
    }
  });
  await step('a dropdown opens and picks an option with the keyboard', async () => {
    await click(QualityDropdown.x, QualityDropdown.y);  // opens it and focuses it
    await sleep(150);
    await key('ArrowDown', 'ArrowDown', 40, '');      // Medium -> High
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: quality High/, 'dropdown');
  });
  await step('the layout panel undoes and redoes the quality change', async () => {
    await click(UndoButton.x, UndoButton.y);
    await expectLine(/sandbox: undo Quality, volume 50, quality 1/, 'undo');
    await click(RedoButton.x, RedoButton.y);
    await expectLine(/sandbox: redo Quality, volume 50, quality 2/, 'redo');
  });
  await step('dragging in the color picker changes the theme accent', async () => {
    // The saturation/value field is the picker's top square (as wide as the picker).
    const left = AccentPicker.x - (AccentPicker.w / 2);
    const top = AccentPicker.y - (AccentPicker.h / 2);
    await drag([left + 120, top + 20], [left + 30, top + 100]);
    await expectLine(/sandbox: accent #[0-9A-F]{6}/, 'accent');
  });
  await step('dropping a row on another reorders the list', async () => {
    await drag([row1.x, row1.y], [row3.x, row3.y + (row3.h * 0.25)]);
    await expectLine(/sandbox: rows Row 2,Row 3,Row 1,Row 4/, 'reorder');
  });
  await step('a right click opens a context menu that the keyboard can use', async () => {
    await rightClick(row3.x, row3.y);
    await expectElement('[role=menu]', 'row menu');
    await key('ArrowDown', 'ArrowDown', 40, '');  // Move to top
    await key('ArrowDown', 'ArrowDown', 40, '');  // Move to bottom
    await key('ArrowDown', 'ArrowDown', 40, '');  // Rename is disabled: back to Move to top
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: menu Move to top on Row \d+/, 'context menu');
  });
  await step('a number field steps by its button; tabs switch by arrow keys', async () => {
    // The plus button is the field's rightmost part.
    await click(CopiesField.x + (CopiesField.w / 2) - 10, CopiesField.y);
    await expectLine(/sandbox: copies 2/, 'number field plus');
    // Dragged sideways on its number (the middle of the field): a step per 4 pixels.
    await drag([CopiesField.x, CopiesField.y], [CopiesField.x + 24, CopiesField.y], 6);
    await expectLine(/sandbox: copies 7$/, 'the number dragged');
    // The first tab sits at the top left of the Tabs entity; clicking it focuses it.
    await click(WidgetTabs.x - (WidgetTabs.w / 2) + 30, WidgetTabs.y - (WidgetTabs.h / 2) + 14);
    await key('ArrowRight', 'ArrowRight', 39, '');
    await expectLine(/sandbox: tab Progress/, 'tab by arrow');
    await key('ArrowRight', 'ArrowRight', 39, '');
    await expectLine(/sandbox: tab Lists/, 'second tab by arrow');
    await ctrlShift('ArrowLeft', 'ArrowLeft', 37);
    await expectLine(/sandbox: tab Lists moved to 1/, 'the tab moved by keyboard');
    await ctrlShift('ArrowRight', 'ArrowRight', 39);
    await expectLine(/sandbox: tab Lists moved to 2/, 'and back');
  });
  await step('the tree view moves, opens a lazily loaded folder and activates by keys', async () => {
    await key('ArrowRight', 'ArrowRight', 39, '');
    await expectLine(/sandbox: tab Tree/, 'the Tree tab');
    // Tab goes from the tab bar to the tree's one Tab stop, its first row ("src", expanded).
    await key('Tab', 'Tab', 9, '');
    await key('ArrowDown', 'ArrowDown', 40, '');
    await expectLine(/sandbox: tree selected main\.cpp/, 'Down');
    await key('*', 'NumpadMultiply', 106, '*');  // the folder beside main.cpp
    await expectLine(/sandbox: tree expanded widgets/, '*');
    await key('End', 'End', 35, '');
    await expectLine(/sandbox: tree selected README\.md/, 'End');
    await key('ArrowUp', 'ArrowUp', 38, '');
    await expectLine(/sandbox: tree selected Downloads/, 'Up');
    await key('ArrowRight', 'ArrowRight', 39, '');
    await expectLine(/sandbox: tree expanded Downloads/, 'Right expands');
    await key('ArrowRight', 'ArrowRight', 39, '');
    await expectLine(/sandbox: tree selected photo\.png/, 'Right goes into the files loaded on opening');
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: tree opened photo\.png/, 'Enter activates');
    // "Numbers" holds 10 000 items: rows exist only around the view; the keys reach them all.
    await key('ArrowLeft', 'ArrowLeft', 37, '');
    await expectLine(/sandbox: tree selected Downloads/, 'Left goes to the folder');
    await key('ArrowUp', 'ArrowUp', 38, '');
    await expectLine(/sandbox: tree selected Numbers/, 'Up');
    await key('ArrowRight', 'ArrowRight', 39, '');
    await expectLine(/sandbox: tree expanded Numbers/, 'Right loads 10 000 items');
    await key('ArrowDown', 'ArrowDown', 40, '');
    await expectLine(/sandbox: tree selected Number 0$/, 'Down into them');
    await key('End', 'End', 35, '');
    await expectLine(/sandbox: tree selected README\.md/, 'End, past them');
    for (const name of ['song\\.ogg', 'a recording .*', 'photo\\.png', 'Downloads', 'Number 9999']) {
      await key('ArrowUp', 'ArrowUp', 38, '');
      await expectLine(new RegExp(`sandbox: tree selected ${name}$`), 'Up');
    }
    // A selection made from code scrolls the tree to it: from the top (Home), the button
    // selects README.md, 10 000 rows down; then the rows at the list's bottom are the last
    // ones (the last numbers, Downloads and its files), and a click there selects one.
    const list = await latestLine(/sandbox: anchor FileTreeView (\S+) (\S+) (\S+) (\S+)/, 'anchor FileTreeView');
    const goTo = await latestLine(/sandbox: anchor TreeGoToReadme (\S+) (\S+)/, 'anchor TreeGoToReadme');
    await key('Home', 'Home', 36, '');
    await expectLine(/sandbox: tree selected src$/, 'Home');
    await click(+goTo[1], +goTo[2]);
    await expectLine(/sandbox: tree selected from code README\.md/, 'the button');
    // The list scrolls smoothly, which can take longer on a slow runner (software WebGL).
    // A click before the scroll ended selects the row passing by, and the list then stays
    // there (it reveals the new selection): each further try starts the scroll again, from
    // where the last one stopped.
    const nearEnd = /sandbox: tree selected (Number 99\d\d|Downloads|photo\.png|a recording .*|song\.ogg)$/;
    await clickUntil(nearEnd, 'a row near the end, scrolled into view', [+list[1], +list[2] + (+list[4] / 2) - 30],
                     async () => { await click(+goTo[1], +goTo[2]); });
    // Drag and drop: back at the top, main.cpp (the second row, a file) dragged down onto
    // a row near the list's bottom asks to move it there; the sandbox agrees.
    await key('Home', 'Home', 36, '');
    await expectLine(/sandbox: tree selected src$/, 'Home again');
    const top = +list[2] - (+list[4] / 2);
    // The list scrolls back smoothly; it is there once a click on the second row finds it.
    await clickUntil(/sandbox: tree selected main\.cpp$/, 'main.cpp, scrolled back to', [+list[1], top + 30],
                     async () => { await key('Home', 'Home', 36, ''); });
    await sleep(600);  // the press of the drag is no double click
    await drag([+list[1], top + 30], [+list[1], top + (+list[4]) - 20], 8);
    await expectLine(/sandbox: tree moved main\.cpp (before|after|into) /, 'a row dragged onto another');
  });
  await step('a checkbox and a toggle switch flip by click and by Space', async () => {
    await click(SoundCheckbox.x, SoundCheckbox.y);
    await expectLine(/sandbox: sound off/, 'checkbox');
    await click(VsyncToggle.x, VsyncToggle.y);  // also focuses it
    await expectLine(/sandbox: vsync on/, 'toggle click');
    await key(' ', 'Space', 32, ' ');
    await expectLine(/sandbox: vsync off/, 'toggle Space');
  });
  await step('a radio group picks an option by click and by arrow keys', async () => {
    await click(DetailRadio.x - (DetailRadio.w / 2) + 8, DetailRadio.y);  // the first option's circle
    await expectLine(/sandbox: detail Low$/, 'click');
    await key('ArrowRight', 'ArrowRight', 39, '');
    await expectLine(/sandbox: detail Mid$/, 'Right');
  });
  await step('a modal dialog blocks the window behind it until it is answered', async () => {
    const dialogAnchor = async (name) => {
      const m = await expectLine(new RegExp(`sandbox: anchor ${name} (\\S+) (\\S+)`), `anchor ${name}`);
      return { x: +m[1], y: +m[2] };
    };
    await click(ResetButton.x, ResetButton.y);
    await dialogAnchor('ResetCancel');
    const confirm = await dialogAnchor('ResetConfirm');
    // Sound is off (the checkbox step); this click behind the dialog must not reach it.
    await click(SoundCheckbox.x, SoundCheckbox.y);
    await click(confirm.x, confirm.y);
    await expectLine(/sandbox: settings reset \(sound was off\)/, 'reset (a blocked click would have turned sound on)');
    // Escape closes it only because the sandbox's dialog asks for that (Modal::closeOnEscape).
    await click(ResetButton.x, ResetButton.y);
    await dialogAnchor('ResetCancel');
    await key('Escape', 'Escape', 27, '');
    await expectLine(/sandbox: reset cancelled \(escape\)/, 'escape');
    // Closed: the checkbox takes clicks again (reset turned sound back on).
    await click(SoundCheckbox.x, SoundCheckbox.y);
    await expectLine(/sandbox: sound off/, 'checkbox after the dialog');
  });
  await step('the context menu sets a State that the checkbox follows', async () => {
    // Sound is off. Sound > On in the window's menu only sets the State; the checkbox is
    // bound to it, so the next click turns it off again (it would turn it on otherwise).
    await rightClick(SoundCheckbox.x, SoundCheckbox.y);
    await expectElement('[role=menu]', 'settings menu');
    await key('ArrowDown', 'ArrowDown', 40, '');
    await key('ArrowRight', 'ArrowRight', 39, '');
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: sound on \(menu\)/, 'menu choice');
    await click(SoundCheckbox.x, SoundCheckbox.y);
    await expectLine(/sandbox: sound off/, 'the checkbox followed the State');
  });
  await step('screen readers find the checkbox in the page and can press it', async () => {
    // The browser's own accessibility tree (what screen readers read), built from the
    // engine's hidden copy of the UI in the page.
    await send('Accessibility.enable');
    const { result } = await send('Accessibility.getFullAXTree');
    const sound = result.nodes.find((n) => n.role?.value === 'checkbox' && n.name?.value === 'Sound');
    if (!sound) {
      throw new Error('no checkbox "Sound" in the accessibility tree');
    }
    const checked = sound.properties?.find((p) => p.name === 'checked')?.value?.value;
    if (checked !== 'false') {
      throw new Error(`Sound should be unchecked, the tree says ${checked}`);
    }
    // A screen reader's "press": a click event on the element (no pointer involved).
    await send('Runtime.evaluate', {
      expression: `document.querySelector('[role=checkbox][aria-label="Sound"]').click()`,
    });
    await expectLine(/sandbox: sound on/, 'the press toggled the checkbox');
  });
  await step('a pad that takes the wheel pans and zooms instead of scrolling the page', async () => {
    // The Gallery's first page: the wheel over the pad pans what it shows, Ctrl+wheel zooms it.
    await move(GalleryZoomPad.x, GalleryZoomPad.y);
    await wheel(GalleryZoomPad.x, GalleryZoomPad.y, 100);
    await expectLine(/sandbox: zoom pad panned/, 'the wheel over the pad');
    await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Control', code: 'ControlLeft', windowsVirtualKeyCode: 17, nativeVirtualKeyCode: 17, modifiers: 2 });
    await wheel(GalleryZoomPad.x, GalleryZoomPad.y, -100, 2);
    await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Control', code: 'ControlLeft', windowsVirtualKeyCode: 17, nativeVirtualKeyCode: 17, modifiers: 0 });
    const zoomed = await expectLine(/sandbox: zoom pad (\d+)%/, 'Ctrl+wheel over the pad');
    if (+zoomed[1] <= 100) {
      throw new Error(`Ctrl+wheel up zoomed the pad to ${zoomed[1]}%, not in`);
    }
  });
  await step('markers follow a new value with a Transition and a Spring', async () => {
    // A card in the Gallery's first page, then back to its tab and down the bar to the last
    // page, "Animation"; its first control is Move.
    await click(GalleryStrip.x - (GalleryStrip.w / 2) + 30, GalleryStrip.y);
    await expectLine(/sandbox: card 1/, 'card');
    await shiftTab();
    for (let i = 0; i < 8; i++) {
      await key('ArrowDown', 'ArrowDown', 40, '');
    }
    await expectLine(/sandbox: gallery Animation/, 'animation page');
    await key('Tab', 'Tab', 9, '');
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: animation move right/, 'move');
    await expectLine(/sandbox: animation transition arrived/, 'the transition arrives');
    await expectLine(/sandbox: animation spring arrived/, 'the spring comes to rest');
    // Back to the first page for the next step.
    await shiftTab();
    for (let i = 0; i < 8; i++) {
      await key('ArrowUp', 'ArrowUp', 38, '');
    }
    await expectLine(/sandbox: gallery Scrolling/, 'back to the first page');
    lines.length = 0;  // the pages passed on the way must not answer the next step's waits
  });
  await step('split panes share their room by a dragged divider; a tab docks into another stack', async () => {
    // A card in the Gallery's first page, then back to its tab and down the bar to the last
    // page, "Docking": a dock space whose split of 2:3 holds a stack beside a stacked split.
    // The outer divider dragged 30 px to the right gives the left stack more.
    await click(GalleryStrip.x - (GalleryStrip.w / 2) + 30, GalleryStrip.y);
    await expectLine(/sandbox: card 1/, 'card');
    await shiftTab();
    for (let i = 0; i < 11; i++) {
      await key('ArrowDown', 'ArrowDown', 40, '');
    }
    await expectLine(/sandbox: gallery Docking/, 'the Docking page');
    const m = await expectLine(/sandbox: anchor GalleryPanes (\S+) (\S+) (\S+) (\S+)/, 'the split');
    const split = { x: +m[1], y: +m[2], w: +m[3], h: +m[4] };
    const divider = [split.x - (split.w / 2) + (0.4 * (split.w - 6)) + 3, split.y];
    await drag(divider, [divider[0] + 30, divider[1]]);
    await expectLine(/sandbox: panes GalleryPanes (\d+) (\d+)/, 'a drag of the divider');
    await sleep(300);  // each move of the drag reports: the last one counts
    const dragged = lines.map((line) => line.match(/sandbox: panes GalleryPanes (\d+) (\d+)/)).filter(Boolean).at(-1);
    if (!dragged) {
      throw new Error('the drag of the divider reported only one move');
    }
    if (!(+dragged[1] > 40 && +dragged[1] + +dragged[2] >= 99)) {
      throw new Error(`the left pane has ${dragged[1]}% after the drag, not more than 40%`);
    }
    // For screen readers the divider is a separator with its position; a double click on it
    // brings the original shares back.
    await expectElement(`[role=separator][aria-orientation=vertical][aria-valuenow="${dragged[1]}"]`, 'the divider for screen readers');
    lines.length = 0;
    await click(divider[0] + 30, divider[1]);
    await click(divider[0] + 30, divider[1]);
    const shares = await expectLine(/sandbox: panes GalleryPanes (40) (60)/, 'a double click on the divider');
    // The left stack's first tab, Files, dragged off its bar into the lower right stack
    // (Output): it joins it.
    await sleep(200);
    const left = split.x - (split.w / 2);
    const top = split.y - (split.h / 2);
    const rightWidth = (split.w - 6) * (+shares[2] / 100);
    const output = [split.x + (split.w / 2) - (rightWidth / 2), split.y + (split.h / 4) + 6];
    await drag([left + 22, top + 11], output, 10);
    await expectLine(/sandbox: dock Files into Output/, 'a tab dropped inside another stack');
    await sleep(300);
    const panesShot = await send('Page.captureScreenshot', { format: 'png' });
    if (panesShot.result?.data) {
      fs.writeFileSync(screenshot.replace(/\.png$/, '-panes.png'), Buffer.from(panesShot.result.data, 'base64'));
    }
    // The pressed divider has focus: back to the tab and up to the first page.
    await shiftTab();
    for (let i = 0; i < 11; i++) {
      await key('ArrowUp', 'ArrowUp', 38, '');
    }
    await expectLine(/sandbox: gallery Scrolling/, 'back to the first page');
    lines.length = 0;
  });
  await step('a template change reaches every card made from it', async () => {
    // A card in the Gallery's first page, then back to its tab and down the bar to the last
    // page, "Templates": three cards made from one template. Color changes the template's
    // color role, Badge adds an entity to it; every card follows.
    await click(GalleryStrip.x - (GalleryStrip.w / 2) + 30, GalleryStrip.y);
    await expectLine(/sandbox: card 1/, 'card');
    await shiftTab();
    for (let i = 0; i < 12; i++) {
      await key('ArrowDown', 'ArrowDown', 40, '');
    }
    await expectLine(/sandbox: gallery Templates/, 'the Templates page');
    await key('Tab', 'Tab', 9, '');  // Color
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: templates color \S+, 3 of 3 cards follow/, 'a new color role on every card');
    await key('Tab', 'Tab', 9, '');  // Badge
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: templates badge on, 3 of 3 cards follow/, 'a badge on every card');
    for (let i = 0; i < 3; i++) {
      await key('Tab', 'Tab', 9, '');  // Add, Revert, Print
    }
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: templates printed \d+ lines, 0 things lost/, 'the template as a file');
    await key('Tab', 'Tab', 9, '');  // Save: a page has no source tree
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: templates file cannot be saved/, 'no saving on the web');
    // The counters below: what their buttons do is a behavior the template names. Break
    // renames a part it needs and back.
    await key('Tab', 'Tab', 9, '');  // the first counter's -
    await key('Tab', 'Tab', 9, '');  // +
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: counter 1$/, 'the counter counts');
    for (let i = 0; i < 3; i++) {
      await key('Tab', 'Tab', 9, '');  // the second counter, Break
    }
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: counters behavior "counter" needs the part "value", which is missing/, 'the missing part');
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: counters work/, 'the behavior again');
    for (let i = 0; i < 9; i++) {
      await shiftTab();
    }
    await shiftTab();
    await shiftTab();
    for (let i = 0; i < 12; i++) {
      await key('ArrowUp', 'ArrowUp', 38, '');
    }
    await expectLine(/sandbox: gallery Scrolling/, 'back to the first page');
    lines.length = 0;
  });
  await step('a list bound to a State adds, sorts, checks off and removes rows by key', async () => {
    // A card in the Gallery's first page, then back to its tab and down the bar to "List".
    await click(GalleryStrip.x - (GalleryStrip.w / 2) + 30, GalleryStrip.y);
    await expectLine(/sandbox: card 1/, 'card');
    await shiftTab();
    for (let i = 0; i < 6; i++) {
      await key('ArrowDown', 'ArrowDown', 40, '');
    }
    await expectLine(/sandbox: gallery List/, 'list page');
    await key('Tab', 'Tab', 9, '');  // the page's text field
    await type('Eggs');
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: list added Eggs/, 'add');
    await key('Tab', 'Tab', 9, '');  // Add
    await key('Tab', 'Tab', 9, '');  // Sort
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: list sorted/, 'sort');
    // Sorted: Apples, Bread, Eggs, Milk. Tab reaches the rows in their new order.
    await key('Tab', 'Tab', 9, '');
    await key(' ', 'Space', 32, ' ');
    await expectLine(/sandbox: list Apples done/, 'check off the first row after sorting');
    await key('Tab', 'Tab', 9, '');  // its delete button
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: list removed Apples/, 'remove');
  });
  await step('a native window opens inside the page and shares the Settings States', async () => {
    // Browsers have one canvas: the Mirror (an OS window on the desktop) is a window in it.
    const anchorOf = async (name) => {
      const m = await expectLine(new RegExp(`sandbox: anchor ${name} (\\S+) (\\S+)`), `anchor ${name}`);
      return { x: +m[1], y: +m[2] };
    };
    await click(MirrorButton.x, MirrorButton.y);
    await expectLine(/sandbox: mirror opened/, 'mirror');
    const sound = await anchorOf('MirrorSound');
    const close = await anchorOf('MirrorClose');
    await click(sound.x, sound.y);
    await expectLine(/sandbox: sound (on|off) \(mirror\)/, 'its checkbox, bound to the Settings State');
    await expectLine(/sandbox: settings now: /, 'the Settings window followed');
    await click(close.x, close.y);
    await expectLine(/sandbox: mirror closed \(button\)/, 'close');
  });
  await step('the Inspector in the page takes its own pointer input; F12 closes it', async () => {
    // The web build has dev tools (PLUM_DEV_TOOLS in the web preset). Without OS windows the
    // Inspector is a window in the page on the dev layer, in a world of its own: over it the
    // pointer goes to it, not to the sandbox under it.
    const anchorOf = async (name) => {
      const m = await expectLine(new RegExp(`sandbox: anchor ${name} (\\S+) (\\S+)`), `anchor ${name}`);
      return { x: +m[1], y: +m[2] };
    };
    await click(DevModeToggle.x, DevModeToggle.y);
    await expectLine(/sandbox: dev mode on$/, 'the switch');
    const title = await anchorOf('InspectorTitle');
    const close = await anchorOf('InspectorClose');
    const rootRow = await anchorOf('InspectorRoot');
    await sleep(300);
    const shot = await send('Page.captureScreenshot', { format: 'png' });
    if (shot.result?.data) {
      fs.writeFileSync(screenshot.replace(/\.png$/, '-dev-mode.png'), Buffer.from(shot.result.data, 'base64'));
    }
    // Its entity tree lists the sandbox's world: a click on the first row selects the root.
    await click(rootRow.x, rootRow.y);
    await expectLine(/sandbox: inspector selected scene #\d+/, 'the root row in the entity tree');
    // Its detail panel shows the root's components: Up in the x position's field moves the
    // scene by a pixel (an undo step of the Inspector), Down moves it back (the same step).
    const positionX = await anchorOf('InspectorPositionX');
    await click(positionX.x, positionX.y);
    await key('ArrowUp', 'ArrowUp', 38, '');
    await expectLine(/sandbox: inspector can undo Change Transform2D\.position\.x/, 'a field edited in the detail panel');
    await key('ArrowDown', 'ArrowDown', 40, '');
    await sleep(100);
    // The Templates tab: the Gallery's card there, its gap edited in the detail panel; the
    // cards follow (and the preview in the render view, an instance too).
    const templatesTab = await anchorOf('InspectorTemplates');
    await click(templatesTab.x, templatesTab.y);
    const cardRow = await anchorOf('InspectorCard');
    await click(cardRow.x, cardRow.y);
    await expectLine(/sandbox: inspector selected GalleryCard #\d+/, 'a template in the Templates tab');
    const below = await anchorOf('InspectorGap');  // under the detail panel's edge: scrolled up
    await wheel(below.x, positionX.y + 60, 200);
    await sleep(700);
    const gapLine = lines.filter((line) => /sandbox: anchor InspectorGap /.test(line)).at(-1);
    if (gapLine === undefined) {
      throw new Error('the detail panel did not scroll');
    }
    const gap = gapLine.match(/InspectorGap (\S+) (\S+)/).slice(1).map(Number);
    await click(gap[0], gap[1]);
    await key('ArrowUp', 'ArrowUp', 38, '');
    await expectLine(/sandbox: template GalleryCard gap 7, 4 of 4 cards follow/, 'every card with the template\'s new gap');
    await expectLine(/sandbox: inspector can undo Change LayoutContainer\.gap/, 'an undo step for the template');
    await sleep(300);
    const templatesShot = await send('Page.captureScreenshot', { format: 'png' });
    if (templatesShot.result?.data) {
      fs.writeFileSync(screenshot.replace(/\.png$/, '-templates.png'), Buffer.from(templatesShot.result.data, 'base64'));
    }
    await key('ArrowDown', 'ArrowDown', 40, '');
    await expectLine(/sandbox: template GalleryCard gap 6, 4 of 4 cards follow/, 'and back');
    // Select mode is on while the Inspector is open: a click on the sandbox selects what is
    // drawn there instead of reaching it, a second click on the same place its parent.
    // Ctrl+Shift+C (Cmd on a Mac) turns it off.
    await expectLine(/sandbox: inspector select mode on/, 'select mode on with the Inspector');
    await click(panelHeader.x, panelHeader.y);
    const picked = await expectLine(/sandbox: inspector selected .*#(\d+)/, 'a click in select mode');
    await sleep(300);  // the pointer rests on it: outlined with its label
    const outlined = await send('Page.captureScreenshot', { format: 'png' });
    if (outlined.result?.data) {
      fs.writeFileSync(screenshot.replace(/\.png$/, '-select-mode.png'), Buffer.from(outlined.result.data, 'base64'));
    }
    // The selection's handles, reported when the selection or the Inspector's last undo
    // step changes (each report names all five; x -1: the selection has no such handle).
    const handlesOf = async () => ({
      rotate: await anchorOf('InspectorRotate'),
      pivot: await anchorOf('InspectorPivot'),
      move: await anchorOf('InspectorMove'),
      right: await anchorOf('InspectorRight'),
      bottomRight: await anchorOf('InspectorBottomRight'),  // unused: at the page's edge here
    });
    const modifier = (type, key, code, vk, bit) =>
      send('Input.dispatchKeyEvent', { type, key, code, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk, modifiers: type === 'keyDown' ? bit : 0 });
    // The round handle turns the selection about its pivot (a laid-out row: its origin);
    // Shift snaps to 15-degree steps: an eighth of a turn and back to upright.
    const row = await handlesOf();
    const turnedBy = (angle) => {
      const [dx, dy] = [row.rotate.x - row.pivot.x, row.rotate.y - row.pivot.y];
      return [row.pivot.x + (Math.cos(angle) * dx) - (Math.sin(angle) * dy), row.pivot.y + (Math.sin(angle) * dx) + (Math.cos(angle) * dy)];
    };
    const eighth = turnedBy(Math.PI / 4);
    await modifier('keyDown', 'Shift', 'ShiftLeft', 16, 8);
    await drag([row.rotate.x, row.rotate.y], eighth);
    await expectLine(/sandbox: inspector can undo Turn /, 'a drag of the rotate handle');
    await handlesOf();  // reported again after the step
    await sleep(300);
    const turnedShot = await send('Page.captureScreenshot', { format: 'png' });
    if (turnedShot.result?.data) {
      fs.writeFileSync(screenshot.replace(/\.png$/, '-handles.png'), Buffer.from(turnedShot.result.data, 'base64'));
    }
    await drag(eighth, [row.rotate.x, row.rotate.y]);
    await modifier('keyUp', 'Shift', 'ShiftLeft', 16, 8);
    await sleep(100);
    // After a drag the next click selects what is there again; the one after it steps up.
    await click(panelHeader.x, panelHeader.y);
    await sleep(100);
    await click(panelHeader.x, panelHeader.y);
    const parent = await expectLine(/sandbox: inspector selected .*#(\d+)/, 'the same place again');
    if (parent[1] === picked[1]) {
      throw new Error(`the second click selected #${parent[1]} again, not its parent`);
    }
    // The panel (free, a fixed width and a fit height): the area beside the pivot moves it,
    // the right edge resizes it (its width rule; the top and bottom handles are hollow: a
    // fit height is never changed; wider, since its content keeps it from getting narrower
    // than it is), Alt scales it. The Inspector's Undo button takes all three back.
    const panel = await handlesOf();
    await drag([panel.move.x, panel.move.y + 30], [panel.move.x - 60, panel.move.y + 30]);
    await expectLine(/sandbox: inspector can undo Move Column/, 'a drag of the area inside the outline');
    const moved = await handlesOf();
    if (Math.abs(moved.right.x - (panel.right.x - 60)) > 1) {
      throw new Error(`the panel's right edge is at ${moved.right.x}, not ${panel.right.x - 60}`);
    }
    await drag([moved.right.x, moved.right.y], [moved.right.x + 40, moved.right.y]);
    await expectLine(/sandbox: inspector can undo Resize Column/, 'a drag of the right edge');
    const resized = await handlesOf();
    if (Math.abs(resized.right.x - (moved.right.x + 40)) > 1) {
      throw new Error(`the resized panel's right edge is at ${resized.right.x}, not ${moved.right.x + 40}`);
    }
    await sleep(300);
    const resizedShot = await send('Page.captureScreenshot', { format: 'png' });
    if (resizedShot.result?.data) {
      fs.writeFileSync(screenshot.replace(/\.png$/, '-resize.png'), Buffer.from(resizedShot.result.data, 'base64'));
    }
    await modifier('keyDown', 'Alt', 'AltLeft', 18, 1);
    await drag([resized.right.x, resized.right.y], [resized.right.x - 30, resized.right.y]);
    await modifier('keyUp', 'Alt', 'AltLeft', 18, 1);
    await expectLine(/sandbox: inspector can undo Scale Column/, 'Alt and a drag of a corner');
    await handlesOf();
    const undo = await anchorOf('InspectorUndo');
    for (const back of ['Resize Column', 'Move Column', 'Turn Row']) {
      await click(undo.x, undo.y);
      await expectLine(new RegExp(`sandbox: inspector can undo ${back}`), `Undo back to ${back}`);
      await handlesOf();
    }
    // The render view below the detail panel shows the panel (the selection) on its own:
    // the pointer over it outlines what is drawn there, its right edge's handle resizes the
    // panel there too, Ctrl+wheel zooms the view about the pointer and the wheel pans it.
    const lastLine = async (pattern, what) => {  // the latest report (earlier ones are stale)
      await sleep(300);
      const matching = lines.filter((line) => pattern.test(line));
      if (matching.length === 0) {
        return expectLine(pattern, what);
      }
      for (const line of matching) {
        lines.splice(lines.indexOf(line), 1);
      }
      return matching.at(-1).match(pattern);
    };
    const viewOf = async () => {
      const zoom = await lastLine(/sandbox: inspector view zoom (\d+)%/, 'the render view\'s zoom');
      const at = async (name) => {
        const m = await lastLine(new RegExp(`sandbox: anchor InspectorView${name} (\\S+) (\\S+)`), `the view's ${name} handle`);
        return { x: +m[1], y: +m[2] };
      };
      return { zoom: +zoom[1], move: await at('Move'), right: await at('Right') };
    };
    const shown = await viewOf();
    await move(shown.move.x + 14, shown.move.y + 10);  // beside the pivot in the middle
    await expectLine(/sandbox: inspector view hovers #\d+/, 'the pointer over the render view');
    await drag([shown.right.x, shown.right.y], [shown.right.x + 30, shown.right.y]);
    await expectLine(/sandbox: inspector can undo Resize Column/, 'a drag of the right handle in the render view');
    await sleep(300);
    const viewShot = await send('Page.captureScreenshot', { format: 'png' });
    if (viewShot.result?.data) {
      fs.writeFileSync(screenshot.replace(/\.png$/, '-render-view.png'), Buffer.from(viewShot.result.data, 'base64'));
    }
    await click(undo.x, undo.y);
    await expectLine(/sandbox: inspector can undo Turn Row/, 'Undo of the resize in the render view');
    const fitted = await viewOf();
    // The same drag canceled by Escape: a label says the size meanwhile, and nothing is left
    // of it. The press gave the view the focus: an arrow key moves the panel.
    const button = (type, name, buttons, x, y) =>
      send('Input.dispatchMouseEvent', { type, x, y, button: type === 'mouseMoved' ? 'none' : name, buttons, clickCount: 1 });
    await button('mouseMoved', 'left', 0, fitted.right.x, fitted.right.y);
    await sleep(60);
    await button('mousePressed', 'left', 1, fitted.right.x, fitted.right.y);
    await sleep(60);
    await button('mouseMoved', 'left', 1, fitted.right.x + 25, fitted.right.y);
    await expectLine(/sandbox: inspector drag \d+ × \d+/, 'the size at the pointer');
    await sleep(200);
    const readoutShot = await send('Page.captureScreenshot', { format: 'png' });
    if (readoutShot.result?.data) {
      fs.writeFileSync(screenshot.replace(/\.png$/, '-readout.png'), Buffer.from(readoutShot.result.data, 'base64'));
    }
    await key('Escape', 'Escape', 27);
    await expectLine(/sandbox: inspector drag over/, 'Escape during the drag');
    await button('mouseReleased', 'left', 0, fitted.right.x + 25, fitted.right.y);
    await sleep(200);
    if (lines.some((line) => /inspector can undo Resize/.test(line))) {
      throw new Error('the canceled drag left an undo step');
    }
    await key('ArrowDown', 'ArrowDown', 40, '');
    await expectLine(/sandbox: inspector can undo Move Column/, 'an arrow key in the render view');
    await click(undo.x, undo.y);
    await expectLine(/sandbox: inspector can undo Turn Row/, 'Undo of the arrow key');
    await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Control', code: 'ControlLeft', windowsVirtualKeyCode: 17, nativeVirtualKeyCode: 17, modifiers: 2 });
    await wheel(fitted.move.x, fitted.move.y, -100, 2);
    await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Control', code: 'ControlLeft', windowsVirtualKeyCode: 17, nativeVirtualKeyCode: 17, modifiers: 0 });
    const zoomed = await viewOf();
    if (zoomed.zoom <= fitted.zoom) {
      throw new Error(`Ctrl+wheel up left the render view at ${zoomed.zoom}%, from ${fitted.zoom}%`);
    }
    await wheel(fitted.move.x, fitted.move.y, 100);
    let panned = await viewOf();
    if (panned.zoom !== zoomed.zoom || !(panned.move.y < zoomed.move.y - 10)) {
      throw new Error(`the wheel did not pan the render view up: ${JSON.stringify(zoomed)} -> ${JSON.stringify(panned)}`);
    }
    // The middle button drags the view.
    const grip = { x: panned.move.x, y: panned.move.y + 60 };
    await button('mouseMoved', 'middle', 0, grip.x, grip.y);
    await sleep(60);
    await button('mousePressed', 'middle', 4, grip.x, grip.y);
    await sleep(60);
    await button('mouseMoved', 'middle', 4, grip.x + 12, grip.y + 6);
    await sleep(60);
    await button('mouseReleased', 'middle', 0, grip.x + 12, grip.y + 6);
    const wheeled = panned;
    panned = await viewOf();
    if (Math.abs(panned.move.x - wheeled.move.x - 12) > 1 || Math.abs(panned.move.y - wheeled.move.y - 6) > 1) {
      throw new Error(`the middle button did not drag the render view: ${JSON.stringify(wheeled)} -> ${JSON.stringify(panned)}`);
    }
    // The modifiers held as keys of their own, as a person presses them (the page tracks
    // them from their key events).
    const mac = process.platform === 'darwin';
    const primary = mac ? { key: 'Meta', code: 'MetaLeft', vk: 91, bit: 4 } : { key: 'Control', code: 'ControlLeft', vk: 17, bit: 2 };
    const keyEvent = (type, key, code, vk, modifiers) =>
      send('Input.dispatchKeyEvent', { type, key, code, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk, modifiers });
    await keyEvent('keyDown', primary.key, primary.code, primary.vk, primary.bit);
    await keyEvent('keyDown', 'Shift', 'ShiftLeft', 16, primary.bit | 8);
    await keyEvent('keyDown', 'C', 'KeyC', 67, primary.bit | 8);
    await keyEvent('keyUp', 'C', 'KeyC', 67, primary.bit | 8);
    await keyEvent('keyUp', 'Shift', 'ShiftLeft', 16, primary.bit);
    await keyEvent('keyUp', primary.key, primary.code, primary.vk, 0);
    await expectLine(/sandbox: inspector select mode off/, 'Ctrl+Shift+C');
    // The Assets tab: the sandbox's asset folder. The first row is the fonts folder; Right
    // opens it, Down selects its first font, which is previewed.
    const assetsTab = await anchorOf('InspectorAssetsTab');
    await click(assetsTab.x, assetsTab.y);
    const folder = await anchorOf('InspectorAsset');
    await click(folder.x, folder.y);
    await expectLine(/sandbox: inspector asset fonts$/, 'the first folder in the Assets panel');
    await key('ArrowRight', 'ArrowRight', 39, '');
    await sleep(200);
    await key('ArrowDown', 'ArrowDown', 40, '');
    await expectLine(/sandbox: inspector asset fonts\/Inter-Regular\.otf$/, 'the first font in the folder');
    await sleep(300);
    const assetShot = await send('Page.captureScreenshot', { format: 'png' });
    if (assetShot.result?.data) {
      fs.writeFileSync(screenshot.replace(/\.png$/, '-assets.png'), Buffer.from(assetShot.result.data, 'base64'));
    }
    // An image dragged from the panel onto the render view: a new child of what is there.
    await click(folder.x, folder.y);
    await key('ArrowLeft', 'ArrowLeft', 37, '');
    await key('ArrowDown', 'ArrowDown', 40, '');
    await expectLine(/sandbox: inspector asset images$/, 'the images folder');
    await key('ArrowRight', 'ArrowRight', 39, '');
    await sleep(200);
    // By its first letter: a tiny one, so the panel it goes into keeps its size and place.
    await key('p', 'KeyP', 80, 'p');
    await expectLine(/sandbox: inspector asset images\/pixels-4x2\.png$/, 'an image');
    const imageRow = await anchorOf('InspectorAssetImage');
    const target = { x: panned.move.x, y: panned.move.y + 60 };  // its middle is above the visible part
    const mouse = (type, x, y, buttons) =>
      send('Input.dispatchMouseEvent', { type, x, y, button: type === 'mouseMoved' ? 'none' : 'left', buttons, clickCount: 1 });
    await mouse('mouseMoved', imageRow.x, imageRow.y, 0);
    await sleep(60);
    await mouse('mousePressed', imageRow.x, imageRow.y, 1);
    await sleep(60);
    for (let i = 1; i <= 8; ++i) {
      await mouse('mouseMoved', imageRow.x + ((target.x - imageRow.x) * i) / 8, imageRow.y + ((target.y - imageRow.y) * i) / 8, 1);
      await sleep(40);
    }
    await sleep(200);
    const dragShot = await send('Page.captureScreenshot', { format: 'png' });
    if (dragShot.result?.data) {
      fs.writeFileSync(screenshot.replace(/\.png$/, '-asset-drag.png'), Buffer.from(dragShot.result.data, 'base64'));
    }
    await mouse('mouseReleased', target.x, target.y, 0);
    await expectLine(/sandbox: inspector can undo Add Image/, 'the image dropped on the render view');
    // Its handles in the view give it another size.
    await sleep(300);
    const imageGrip = await anchorOf('InspectorViewRight');
    await drag([imageGrip.x, imageGrip.y], [imageGrip.x + 60, imageGrip.y + 40]);
    await expectLine(/sandbox: inspector can undo Resize Image/, 'the dropped image resized by its handle');
    await sleep(300);
    const resizeShot = await send('Page.captureScreenshot', { format: 'png' });
    if (resizeShot.result?.data) {
      fs.writeFileSync(screenshot.replace(/\.png$/, '-image-resize.png'), Buffer.from(resizeShot.result.data, 'base64'));
    }
    await click(undo.x, undo.y);
    await expectLine(/sandbox: inspector can undo Add Image/, 'its size back');
    await click(undo.x, undo.y);
    // The Theme tab: a new theme, which the sandbox's own list of themes follows.
    const themeTab = await anchorOf('InspectorThemeTab');
    await click(themeTab.x, themeTab.y);
    const newTheme = await anchorOf('InspectorNewTheme');
    await click(newTheme.x, newTheme.y);
    await expectLine(/sandbox: theme New theme of 4/, 'a theme added in the Theme panel');
    await sleep(300);
    const themeShot = await send('Page.captureScreenshot', { format: 'png' });
    if (themeShot.result?.data) {
      fs.writeFileSync(screenshot.replace(/\.png$/, '-theme.png'), Buffer.from(themeShot.result.data, 'base64'));
    }
    // Dragged by its title, then closed by its own button where it went: both reach the
    // Inspector (its close button turns dev mode off, which the sandbox reports).
    // Sideways: it is nearly as tall as the page, which it stays inside (keepInView).
    await drag([title.x, title.y], [title.x + 400, title.y]);
    await sleep(200);
    await click(close.x + 400, close.y);
    await expectLine(/sandbox: dev mode off/, 'its close button, after the drag');
    // Again, and F12 closes it, also after a click on it gave it the keys.
    await click(DevModeToggle.x, DevModeToggle.y);
    await expectLine(/sandbox: dev mode on$/, 'the switch again');
    const again = await anchorOf('InspectorTitle');
    await click(again.x, again.y);
    await key('F12', 'F12', 123);
    await expectLine(/sandbox: dev mode off/, 'F12');
  });
  await step('a middle click on a closable tab closes it', async () => {
    // The first tab of the Gallery's vertical bar.
    const at = [GalleryTabs.x - (GalleryTabs.w / 2) + 25, GalleryTabs.y - (GalleryTabs.h / 2) + 12];
    await move(...at);
    for (const [type, held] of [['mousePressed', 4], ['mouseReleased', 0]]) {
      await send('Input.dispatchMouseEvent', { type, x: at[0], y: at[1], button: 'middle', buttons: held, clickCount: 1 });
      await sleep(60);
    }
    await expectLine(/sandbox: gallery closed Scrolling/, 'the tab closed');
  });
  await step('dragging the header moves the panel by the same distance', async () => {
    await drag([panelHeader.x, panelHeader.y], [panelHeader.x - 300, panelHeader.y - 150]);
    const from = await expectLine(/sandbox: panel from (\S+) (\S+)/, 'drag start');
    const to = await expectLine(/sandbox: panel at (\S+) (\S+)/, 'drag end');
    const dx = to[1] - from[1];
    const dy = to[2] - from[2];
    if (Math.abs(dx + 300) > 1 || Math.abs(dy + 150) > 1) {
      throw new Error(`moved by ${dx}, ${dy} instead of -300, -150`);
    }
  });
  await step('settings and the selected tab are back after a reload', async () => {
    // Away from the defaults (sound on, vsync off, Mid, the Numbers tab), whatever the steps
    // before left; the Tree tab is still selected from the tree's step.
    const set = async (toggle, name, wanted) => {
      await click(toggle.x, toggle.y);
      const now = await expectLine(new RegExp(`sandbox: ${name} (on|off)$`), name);
      if (now[1] !== wanted) {
        await click(toggle.x, toggle.y);
        await expectLine(new RegExp(`sandbox: ${name} ${wanted}$`), `${name} again`);
      }
    };
    await set(SoundCheckbox, 'sound', 'off');
    await set(VsyncToggle, 'vsync', 'on');
    await click(DetailRadio.x - (DetailRadio.w / 2) + 8, DetailRadio.y);
    await key('ArrowRight', 'ArrowRight', 39, '');
    await key('ArrowRight', 'ArrowRight', 39, '');
    await expectLine(/sandbox: detail High$/, 'detail');
    await sleep(2000);  // changes are written up to a second later
    lines.length = 0;
    await send('Page.reload');
    await expectLine(/sandbox: settings now: sound off, vsync on, detail High/, 'the saved settings', 60000);
    await expectElement('[role=tab][aria-label="Tree"][aria-selected="true"]', 'the saved tab', 30000);
  });
}

await sleep(300);
const shot = await send('Page.captureScreenshot', { format: 'png' });
if (shot.result?.data) {
  fs.writeFileSync(screenshot, Buffer.from(shot.result.data, 'base64'));
}
if (errors.length > 0) {
  results.push(`FAIL no uncaught errors: ${errors[0]}`);
}
console.log('--- results');
for (const r of results) {
  console.log(r);
}
console.log(`--- screenshot: ${screenshot}`);
ws.close();
process.exit(results.every((r) => r.startsWith('PASS')) ? 0 : 1);
