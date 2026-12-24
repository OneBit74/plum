// SPDX-License-Identifier: MPL-2.0
// Drives the web sandbox in headless Chromium in real time over the DevTools protocol and
// checks what the engine reports on the console ("sandbox: ..." lines, see
// sandbox/sandbox.hpp): clicks (including one shorter than a frame), typing into a text
// field, reordering list rows by drag and drop, and dragging the layout panel. Fails on
// uncaught page errors. Only what needs a real page: what the controls themselves do is
// tested natively, in milliseconds (tests/sandbox_test.cpp). Synthetic DOM events with
// --virtual-time-budget do not work for this: the page renders no frames between them, so
// frame-polled input never sees them.
//
//   node tools/web-interaction-test.mjs <devtools-port> <page-url> <screenshot.png>
// (tools/web-interaction-test.sh starts the server and Chromium.)
import fs from 'node:fs';
import os from 'node:os';

const [port, url, screenshot] = process.argv.slice(2);
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// Asks the browser until it answers (it is still starting), at most 20 seconds.
async function ask(path) {
  for (let i = 0; i < 100; ++i) {
    try {
      return await (await fetch(`http://127.0.0.1:${port}/json${path}`)).json();
    } catch {
      await sleep(200);
    }
  }
  return null;
}
const findPage = async () => (await ask(''))?.find((t) => t.type === 'page');
let page = await findPage();
if (!page) {
  // Started without a window (macOS, web-interaction-test.sh): one that stays in the background.
  const browser = new WebSocket((await ask('/version')).webSocketDebuggerUrl);
  await new Promise((resolve) => browser.addEventListener('open', resolve));
  browser.send(JSON.stringify({ id: 1, method: 'Target.createTarget',
                                params: { url: 'about:blank', newWindow: true, background: true, width: 1280, height: 720 } }));
  await new Promise((resolve) => browser.addEventListener('message', resolve));
  browser.close();
  page = await findPage();
}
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

// Waits until the page has drawn `count` more frames. The engine runs inside animation
// frames, so after two the input sent before has been handled by one whole engine frame, and
// after three what it opened has been built and focused, however slow the frames are.
async function frames(count = 3) {
  const { result } = await send('Runtime.evaluate', {
    expression: `new Promise((resolve) => {
      let left = ${count};
      const next = () => (left-- > 0 ? requestAnimationFrame(next) : resolve(true));
      next();
      setTimeout(() => resolve(false), ${count * 5000});
    })`,
    awaitPromise: true,
    returnByValue: true,
  });
  if (result?.result?.value !== true) {
    throw new Error('the page draws no frames (display asleep, or the engine is stuck)');
  }
}
// For what takes time rather than frames (smooth scrolling, a pointer resting, animations).
async function pause(ms) {
  await sleep(ms);
  await frames();
}
// Saves a picture of the page next to the last one: <screenshot>-<name>.png.
async function shoot(name) {
  const shot = await send('Page.captureScreenshot', { format: 'png' });
  if (shot.result?.data) {
    fs.writeFileSync(name ? screenshot.replace(/\.png$/, `-${name}.png`) : screenshot, Buffer.from(shot.result.data, 'base64'));
  }
  // For the picture Chrome leaves the page's emulated scale for the screen's: input sent before
  // it is back arrives at twice its coordinates on a Retina display (a release then hit nothing).
  for (let i = 0; pointer && i < 50; ++i) {
    await mouse('mouseMoved', pointer.x, pointer.y);
    await frames(1);
    const seen = await send('Runtime.evaluate', { expression: 'window.plumPointerSeen', returnByValue: true });
    const at = seen.result?.result?.value;
    if (at && Math.abs(at[0] - pointer.x) <= 1 && Math.abs(at[1] - pointer.y) <= 1) {
      return;
    }
    console.log(`note: after a picture the pointer was at ${at} instead of ${pointer.x} ${pointer.y}`);
    await sleep(50);
  }
}

// Input. Each step waits for the frames that handle it.
let buttons = 0;
let pointer = null;  // where it was sent last
const mouse = (type, x, y) => {
  pointer = { x, y };
  return send('Input.dispatchMouseEvent', {
    type, x, y, buttons, clickCount: 1,
    button: type === 'mouseMoved' && buttons === 0 ? 'none' : 'left',
  });
};
async function move(x, y) { await mouse('mouseMoved', x, y); await frames(2); }
async function down(x, y) { buttons = 1; await mouse('mousePressed', x, y); await frames(2); }
async function up(x, y) { buttons = 0; await mouse('mouseReleased', x, y); await frames(2); }
async function click(x, y) { await move(x, y); await down(x, y); await up(x, y); }
// The wheel at (x, y): `deltaY` < 0 turns it away from the user (as a browser reports it).
// `modifiers`: the CDP bits of keys held (2: Ctrl), which must also be down as keys of
// their own (the page tracks modifiers from their key events). The pointer moves there
// first: the page takes the pointer's position from moves, not from wheel events.
async function wheel(x, y, deltaY, modifiers = 0) {
  await move(x, y);
  await send('Input.dispatchMouseEvent', { type: 'mouseWheel', x, y, deltaX: 0, deltaY, modifiers, buttons: 0 });
  await frames();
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
  await frames();
}
// Press and release back to back, before a frame can run in between.
async function tap(x, y) {
  buttons = 1;
  mouse('mousePressed', x, y);
  buttons = 0;
  await mouse('mouseReleased', x, y);
  await frames();
}
// Two clicks sent at once: they must come within 0.4 s of the engine's clock, which a busy
// machine's frames between them could take. The engine handles all of a frame's buttons in order.
async function doubleClick(x, y) {
  await move(x, y);
  for (let i = 0; i < 2; ++i) {
    buttons = 1;
    mouse('mousePressed', x, y);
    buttons = 0;
    mouse('mouseReleased', x, y);
  }
  await frames(4);
}
async function key(keyName, code, vk, text) {
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: keyName, code, text, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: keyName, code, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk });
  await frames();
}
// Shift+Tab: Shift is held as its own key, as a person presses it.
async function shiftTab() {
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Shift', code: 'ShiftLeft', windowsVirtualKeyCode: 16, nativeVirtualKeyCode: 16, modifiers: 8 });
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Tab', code: 'Tab', windowsVirtualKeyCode: 9, nativeVirtualKeyCode: 9, modifiers: 8 });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Tab', code: 'Tab', windowsVirtualKeyCode: 9, nativeVirtualKeyCode: 9, modifiers: 8 });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Shift', code: 'ShiftLeft', windowsVirtualKeyCode: 16, nativeVirtualKeyCode: 16 });
  await frames();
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
  await frames();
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
  await frames(4);  // a later report of the same frame or the next ones
  for (const line of [...lines]) {
    const later = line.match(pattern);
    if (later) {
      lines.splice(lines.indexOf(line), 1);
      match = later;
    }
  }
  return match;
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
    // How fast the page draws, and the last buttons it saw: a slow machine or a lost release.
    const start = performance.now();
    const drew = await frames(4).then(() => true, () => false);
    const buttonsSeen = await send('Runtime.evaluate', { expression: '(window.plumButtonsSeen ?? []).join(", ")', returnByValue: true });
    results.push(`FAIL ${name}: ${error.message} (${drew ? `${Math.round((performance.now() - start) / 4)} ms a frame` : 'no frames'}; ` +
                 `buttons: ${buttonsSeen.result?.result?.value}; focus: ${focus.result?.result?.value})`);
    await shoot(`failed-${results.length}`);
  }
}

await send('Runtime.enable');
await send('Page.enable');
if (process.platform === 'darwin') {
  // The browser is a real window here (web-browser.sh), and the pointer of whoever uses the Mac
  // reaches a page on the screen: a drag of theirs once changed a number field. macOS keeps a
  // corner of every window visible: this one's is a pixel wide, at the bottom right.
  const evaluate = async (expression) =>
    (await send('Runtime.evaluate', { expression, returnByValue: true })).result?.result?.value;
  const [width, height] = await evaluate('[screen.width, screen.height]');
  const { result } = await send('Browser.getWindowForTarget');
  await send('Browser.setWindowBounds', { windowId: result.windowId, bounds: { left: width - 1, top: height } });
  await sleep(300);
  if (!(await evaluate('screenX >= screen.width - 10'))) {
    console.log('note: the page is on the screen: do not use the pointer during the test');
  }
}
await send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 720, deviceScaleFactor: 1, mobile: false });
await send('Page.addScriptToEvaluateOnNewDocument', {
  source: `{
    window.plumButtonsSeen = [];
    window.addEventListener('mousemove', (e) => { window.plumPointerSeen = [e.clientX, e.clientY]; }, true);
    for (const type of ['mousedown', 'mouseup']) {
      window.addEventListener(type, (e) => {
        window.plumButtonsSeen = [...window.plumButtonsSeen.slice(-3), type + ' ' + Math.round(e.clientX) + ' ' + Math.round(e.clientY)];
      }, true);
    }
  }`,
});
// PLUM_SLOW_FRAMES=<ms>: every frame comes that much later, as on a busy machine that draws
// in software. Finds steps (and widgets) that count on fast frames. Up to about 180: slower
// ones leave no time for a double click.
const slow = Number(process.env.PLUM_SLOW_FRAMES ?? 0);
if (slow > 0) {
  await send('Page.addScriptToEvaluateOnNewDocument', {
    source: `{
      const frame = window.requestAnimationFrame.bind(window);
      window.requestAnimationFrame = (callback) => frame(() => setTimeout(() => callback(performance.now()), ${slow}));
    }`,
  });
}
// What draws the page (web-browser.sh chooses it). PLUM_WEB_GPU=1 asks for the GPU: a browser
// that cannot use it draws in software without a word.
await step('WebGL draws with what was asked for', async () => {
  const { result } = await send('Runtime.evaluate', {
    expression: `(() => {
      const gl = document.createElement('canvas').getContext('webgl2');
      const info = gl && gl.getExtension('WEBGL_debug_renderer_info');
      return gl ? gl.getParameter(info ? info.UNMASKED_RENDERER_WEBGL : gl.RENDERER) : 'none';
    })()`,
    returnByValue: true,
  });
  const renderer = String(result?.result?.value ?? 'none');
  console.log(`WebGL: ${renderer}`);
  if (process.env.PLUM_WEB_GPU === '1' && /^none$|swiftshader|llvmpipe|softpipe|software|basic render/i.test(renderer)) {
    throw new Error(`PLUM_WEB_GPU=1, but the browser does not draw on the GPU: ${renderer}`);
  }
});

await send('Page.navigate', { url });

const anchors = {};
await step('the sandbox starts and reports its controls', async () => {
  await expectLine(/renderer: bgfx backend/, 'bgfx start', 60000);
  for (const name of ['OK', 'panelHeader', 'NameField', 'row1', 'row3', 'QualityDropdown', 'SoundCheckbox', 'VsyncToggle', 'CopiesField', 'WidgetTabs', 'GalleryStrip', 'GalleryTabs', 'MirrorButton', 'FilesButton', 'DevModeToggle', 'DetailRadio', 'GalleryZoomPad', 'KeysOpen']) {
    const m = await expectLine(new RegExp(`sandbox: anchor ${name} (\\S+) (\\S+) (\\S+) (\\S+)`), `anchor ${name}`, 30000);
    anchors[name] = { x: +m[1], y: +m[2], w: +m[3], h: +m[4] };
  }
});

if (results.every((r) => r.startsWith('PASS'))) {
  const {OK, panelHeader, NameField, row1, row3, QualityDropdown, SoundCheckbox, VsyncToggle, CopiesField, WidgetTabs, GalleryStrip, GalleryTabs, MirrorButton, FilesButton, DevModeToggle, DetailRadio, GalleryZoomPad, KeysOpen} = anchors;
  await step('a click clicks', async () => {
    await click(OK.x, OK.y);
    await expectLine(/sandbox: OK clicked 1x/, 'click');
  });
  await step('a click shorter than a frame clicks', async () => {
    await tap(OK.x, OK.y);
    await expectLine(/sandbox: OK clicked 2x/, 'tap');
  });
  await step('the pointer has the shape of what it is over', async () => {
    const cursor = async () =>
        (await send('Runtime.evaluate', {expression: 'getComputedStyle(document.getElementById(\'canvas\')).cursor', returnByValue: true}))
            .result?.result?.value;
    for (const [{x, y}, expected] of [[NameField, 'text'], [OK, 'default'], [NameField, 'text']]) {
      await move(x, y);
      if ((await cursor()) !== expected) {
        throw new Error(`the cursor is ${await cursor()}, not ${expected}`);
      }
    }
    await move(OK.x, OK.y);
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
    await frames();
    if (!((await textarea('parseFloat(el.style.left)')) > before)) {
      throw new Error('the caret did not move behind the composition');
    }
    // The clause being converted is what the browser selects.
    await send('Input.imeSetComposition', { text: '\u4eee\u540d', selectionStart: 0, selectionEnd: 1 });
    await expectLine(/sandbox: composing "\u4eee\u540d", clause "\u4eee"/, 'clause');
    // A key of the input method: not the field's (it would submit).
    await send('Input.dispatchKeyEvent', { type: 'rawKeyDown', key: 'Process', code: 'Enter', windowsVirtualKeyCode: 229, nativeVirtualKeyCode: 229 });
    await send('Input.insertText', { text: '\u4eee\u540d' });
    await frames();
    await key('Enter', 'Enter', 13, '\r');
    const [, submitted] = await expectLine(/sandbox: Name submitted "(.*)"/, 'submit');
    if (submitted !== 'hi p\u00e4sted\u4eee\u540d') {
      throw new Error(`submitted "${submitted}"`);
    }
  });
  await step('text that arrives without keys is typed; a button takes the focus back', async () => {
    await click(NameField.x, NameField.y);
    await send('Input.insertText', { text: '\u{1f600}!' });  // an emoji picker
    await frames();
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
    await frames();
    await key('ArrowDown', 'ArrowDown', 40, '');      // Medium -> High
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: quality High/, 'dropdown');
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
  await step('tabs switch by arrow keys', async () => {
    // The number field's plus button (its rightmost part) also brings the window to the front.
    await click(CopiesField.x + (CopiesField.w / 2) - 10, CopiesField.y);
    await expectLine(/sandbox: copies 2/, 'number field plus');
    // The first tab sits at the top left of the Tabs entity; clicking it focuses it. The last
    // one, Tree, must be back after the reload at the end.
    await click(WidgetTabs.x - (WidgetTabs.w / 2) + 30, WidgetTabs.y - (WidgetTabs.h / 2) + 14);
    for (const tab of ['Progress', 'Lists', 'Tree']) {
      await key('ArrowRight', 'ArrowRight', 39, '');
      await expectLine(new RegExp(`sandbox: tab ${tab}`), 'tab by arrow');
    }
  });
  await step('a checkbox and a toggle switch flip by click and by Space', async () => {
    await click(SoundCheckbox.x, SoundCheckbox.y);
    await expectLine(/sandbox: sound off/, 'checkbox');
    await click(VsyncToggle.x, VsyncToggle.y);  // also focuses it
    await expectLine(/sandbox: vsync on/, 'toggle click');
    await key(' ', 'Space', 32, ' ');
    await expectLine(/sandbox: vsync off/, 'toggle Space');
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
  await step('split panes share their room by a dragged divider; a tab docks into another stack', async () => {
    // A card in the Gallery's first page, then back to its tab and down the bar to
    // "Docking": a dock space whose split of 2:3 holds a stack beside a stacked split.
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
    await pause(300);  // each move of the drag reports: the last one counts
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
    await doubleClick(divider[0] + 30, divider[1]);
    const shares = await expectLine(/sandbox: panes GalleryPanes (40) (60)/, 'a double click on the divider');
    // The left stack's first tab, Files, dragged off its bar into the lower right stack
    // (Output): it joins it.
    await pause(200);
    const left = split.x - (split.w / 2);
    const top = split.y - (split.h / 2);
    const rightWidth = (split.w - 6) * (+shares[2] / 100);
    const output = [split.x + (split.w / 2) - (rightWidth / 2), split.y + (split.h / 4) + 6];
    await drag([left + 22, top + 11], output, 10);
    await expectLine(/sandbox: dock Files into Output/, 'a tab dropped inside another stack');
    await pause(300);
    await shoot('panes');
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
    // but one, "Templates": three cards made from one template. Color changes the template's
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
    await expectLine(/sandbox: templates variant follows the badge, keeps its color/, 'the card made from a variant');
    await pause(300);
    await shoot('templates-page');
    for (let i = 0; i < 3; i++) {
      await key('Tab', 'Tab', 9, '');  // Add, Revert, Apply
    }
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: templates applied Own, on 3 of 3 cards/, 'a card\'s title given to the template');
    await key('Tab', 'Tab', 9, '');  // Print
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: templates printed \d+ lines, 0 things lost/, 'the template as a file');
    await key('Tab', 'Tab', 9, '');  // Save: a page has no source tree
    await key('Enter', 'Enter', 13, '\r');
    await expectLine(/sandbox: templates file cannot be saved/, 'no saving on the web');
    // The counters below: what their buttons do is a behavior the template names. Break
    // renames a part it needs and back.
    await key('Tab', 'Tab', 9, '');  // Ornate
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
    for (let i = 0; i < 13; i++) {
      await shiftTab();
    }
    // One further down, the last page: elements drawn by the sandbox's own shaders (a picture to look at).
    await key('ArrowDown', 'ArrowDown', 40, '');
    await expectLine(/sandbox: gallery Materials/, 'the Materials page');
    await pause(300);
    await shoot('materials');
    for (let i = 0; i < 13; i++) {
      await key('ArrowUp', 'ArrowUp', 38, '');
    }
    await expectLine(/sandbox: gallery Scrolling/, 'back to the first page');
    lines.length = 0;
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
    await pause(300);
    await shoot('dev-mode');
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
    await frames();
    // The Templates tab: the Gallery's card there, its gap edited in the detail panel; the
    // cards follow (and the preview in the render view, an instance too).
    const templatesTab = await anchorOf('InspectorTemplates');
    await click(templatesTab.x, templatesTab.y);
    const cardRow = await anchorOf('InspectorCard');
    await click(cardRow.x, cardRow.y);
    await expectLine(/sandbox: inspector selected GalleryCard #\d+/, 'a template in the Templates tab');
    const below = await anchorOf('InspectorGap');  // under the detail panel's edge: scrolled up
    await wheel(below.x, positionX.y + 60, 200);
    await pause(700);
    const gapLine = lines.filter((line) => /sandbox: anchor InspectorGap /.test(line)).at(-1);
    if (gapLine === undefined) {
      throw new Error('the detail panel did not scroll');
    }
    const gap = gapLine.match(/InspectorGap (\S+) (\S+)/).slice(1).map(Number);
    await click(gap[0], gap[1]);
    await key('ArrowUp', 'ArrowUp', 38, '');
    await expectLine(/sandbox: template GalleryCard gap 7, 4 of 4 cards follow/, 'every card with the template\'s new gap');
    await expectLine(/sandbox: inspector can undo Change LayoutContainer\.gap/, 'an undo step for the template');
    await pause(300);
    await shoot('templates');
    await key('ArrowDown', 'ArrowDown', 40, '');
    await expectLine(/sandbox: template GalleryCard gap 6, 4 of 4 cards follow/, 'and back');
    // A variant of it: made, named at once, its gap changed (the cards keep theirs), and the
    // change taken back in the list above the components.
    const newVariant = await anchorOf('InspectorNewVariant');
    await click(newVariant.x, newVariant.y);
    await expectLine(/sandbox: inspector variant GalleryCardVariant of GalleryCard, 0 changes/, 'a new variant');
    await type('Tight');
    await key('Enter', 'Enter', 13);
    await expectLine(/sandbox: inspector variant Tight of GalleryCard, 0 changes/, 'the name typed at once');
    await pause(300);
    const lastAnchor = (name) => {
      const line = lines.filter((l) => l.includes(`sandbox: anchor ${name} `)).at(-1);
      if (line === undefined) {
        throw new Error(`no anchor ${name}`);
      }
      return line.match(new RegExp(`anchor ${name} (\\S+) (\\S+)`)).slice(1).map(Number);
    };
    await click(...lastAnchor('InspectorGap'));
    await key('ArrowUp', 'ArrowUp', 38, '');
    await expectLine(/sandbox: inspector variant Tight of GalleryCard, 1 changes/, 'the variant differs');
    await wheel(below.x, positionX.y + 60, -2000);
    await pause(700);
    await shoot('variant');
    await click(...lastAnchor('InspectorRevertChanges'));
    await expectLine(/sandbox: inspector variant Tight of GalleryCard, 0 changes/, 'and follows its base again');
    // Select mode is on while the Inspector is open: a click on the sandbox selects what is
    // drawn there instead of reaching it, a second click on the same place its parent.
    // Ctrl+Shift+C (Cmd on a Mac) turns it off.
    await expectLine(/sandbox: inspector select mode on/, 'select mode on with the Inspector');
    await click(panelHeader.x, panelHeader.y);
    const picked = await expectLine(/sandbox: inspector selected .*#(\d+)/, 'a click in select mode');
    await pause(300);  // the pointer rests on it: outlined with its label
    await shoot('select-mode');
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
    await pause(300);
    await shoot('handles');
    await drag(eighth, [row.rotate.x, row.rotate.y]);
    await modifier('keyUp', 'Shift', 'ShiftLeft', 16, 8);
    await frames();
    // After a drag the next click selects what is there again; the one after it steps up.
    await click(panelHeader.x, panelHeader.y);
    await frames();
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
    await pause(300);
    await shoot('resize');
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
      await pause(300);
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
    await pause(300);
    await shoot('render-view');
    await click(undo.x, undo.y);
    await expectLine(/sandbox: inspector can undo Turn Row/, 'Undo of the resize in the render view');
    const fitted = await viewOf();
    // The same drag canceled by Escape: a label says the size meanwhile, and nothing is left
    // of it. The press gave the view the focus: an arrow key moves the panel.
    const button = (type, name, buttons, x, y) =>
      send('Input.dispatchMouseEvent', { type, x, y, button: type === 'mouseMoved' ? 'none' : name, buttons, clickCount: 1 });
    await button('mouseMoved', 'left', 0, fitted.right.x, fitted.right.y);
    await frames(2);
    await button('mousePressed', 'left', 1, fitted.right.x, fitted.right.y);
    await frames(2);
    await button('mouseMoved', 'left', 1, fitted.right.x + 25, fitted.right.y);
    await expectLine(/sandbox: inspector drag \d+ × \d+/, 'the size at the pointer');
    await pause(200);
    await shoot('readout');
    await key('Escape', 'Escape', 27);
    await expectLine(/sandbox: inspector drag over/, 'Escape during the drag');
    await button('mouseReleased', 'left', 0, fitted.right.x + 25, fitted.right.y);
    await pause(200);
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
    await frames(2);
    await button('mousePressed', 'middle', 4, grip.x, grip.y);
    await frames(2);
    await button('mouseMoved', 'middle', 4, grip.x + 12, grip.y + 6);
    await frames(2);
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
    await pause(200);
    await key('ArrowDown', 'ArrowDown', 40, '');
    await expectLine(/sandbox: inspector asset fonts\/Inter-Regular\.otf$/, 'the first font in the folder');
    await pause(300);
    await shoot('assets');
    // An image dragged from the panel onto the render view: a new child of what is there.
    await click(folder.x, folder.y);
    await key('ArrowLeft', 'ArrowLeft', 37, '');
    await key('ArrowDown', 'ArrowDown', 40, '');
    await expectLine(/sandbox: inspector asset images$/, 'the images folder');
    await key('ArrowRight', 'ArrowRight', 39, '');
    await pause(200);
    // By its first letter: a tiny one, so the panel it goes into keeps its size and place.
    await key('p', 'KeyP', 80, 'p');
    await expectLine(/sandbox: inspector asset images\/pixels-4x2\.png$/, 'an image');
    const imageRow = await anchorOf('InspectorAssetImage');
    const target = { x: panned.move.x, y: panned.move.y + 60 };  // its middle is above the visible part
    await move(imageRow.x, imageRow.y);
    await down(imageRow.x, imageRow.y);
    for (let i = 1; i <= 8; ++i) {
      await move(imageRow.x + ((target.x - imageRow.x) * i) / 8, imageRow.y + ((target.y - imageRow.y) * i) / 8);
    }
    await pause(200);
    await shoot('asset-drag');
    await up(target.x, target.y);
    await expectLine(/sandbox: inspector can undo Add Image/, 'the image dropped on the render view');
    // Its handles in the view give it another size.
    await pause(300);
    const imageGrip = await anchorOf('InspectorViewRight');
    await drag([imageGrip.x, imageGrip.y], [imageGrip.x + 60, imageGrip.y + 40]);
    await expectLine(/sandbox: inspector can undo Resize Image/, 'the dropped image resized by its handle');
    await pause(300);
    await shoot('image-resize');
    await click(undo.x, undo.y);
    await expectLine(/sandbox: inspector can undo Add Image/, 'its size back');
    await click(undo.x, undo.y);
    // The Theme tab: a new theme, which the sandbox's own list of themes follows.
    const themeTab = await anchorOf('InspectorThemeTab');
    await click(themeTab.x, themeTab.y);
    const newTheme = await anchorOf('InspectorNewTheme');
    await click(newTheme.x, newTheme.y);
    await expectLine(/sandbox: theme New theme of 5/, 'a theme added in the Theme panel');
    await pause(300);
    await shoot('theme');
    // Dragged by its title, then closed by its own button where it went: both reach the
    // Inspector (its close button turns dev mode off, which the sandbox reports).
    // Sideways: it is nearly as tall as the page, which it stays inside (keepInView).
    await drag([title.x, title.y], [title.x + 400, title.y]);
    await pause(200);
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
  await step('a link in a text opens a new tab, and one of the program does not', async () => {
    const evaluated = async (expression) =>
        (await send('Runtime.evaluate', {expression, returnByValue: true})).result?.result?.value;
    // No page is to open: what would is kept.
    await evaluated('window.plumOpened = []; window.plumOpen = window.open; window.open = (...args) => { window.plumOpened.push(args.join(\' \')); return null; }; 0');
    try {
      await click(GalleryTabs.x - (GalleryTabs.w / 2) + 25, GalleryTabs.y - (GalleryTabs.h / 2) + 12);
      for (let i = 0; i < 3; ++i) {
        await key('ArrowDown', 'ArrowDown', 40, '');
      }
      await expectLine(/sandbox: gallery Text$/, 'the Text page');
      const m = await latestLine(/sandbox: anchor TextLinks (\S+) (\S+) (\S+) (\S+)/, 'anchor TextLinks');
      const left = +m[1] - (+m[3] / 2);
      await click(left + 70, +m[2]);
      await expectLine(/sandbox: link https:\/\/example.com\/$/, 'the link');
      await frames();
      const opened = await evaluated('window.plumOpened.join("|")');
      if (opened !== 'https://example.com/ _blank noopener') {
        throw new Error(`opened "${opened}"`);
      }
      await click(left + 170, +m[2]);
      await expectLine(/sandbox: link sandbox:about$/, 'the program\'s link');
      await key('Escape', 'Escape', 27, '');
      await expectLine(/sandbox: about closed/, 'the about box closed');
      if ((await evaluated('window.plumOpened.length')) !== 1) {
        throw new Error('the program\'s own link went to the browser');
      }
    } finally {
      await evaluated('window.open = window.plumOpen; 0');
    }
  });
  await step('read-only code is selected and copied, not typed into', async () => {
    await click(GalleryTabs.x - (GalleryTabs.w / 2) + 25, GalleryTabs.y - (GalleryTabs.h / 2) + 12);
    for (let i = 0; i < 14; ++i) {
      await key('ArrowDown', 'ArrowDown', 40, '');
    }
    await expectLine(/sandbox: gallery Code$/, 'the Code page');
    const m = await latestLine(/sandbox: anchor CodeToRead (\S+) (\S+) (\S+) (\S+)/, 'anchor CodeToRead');
    const evaluated = async (expression) =>
        (await send('Runtime.evaluate', {expression, returnByValue: true})).result?.result?.value;
    // What is written to the clipboard is kept, the system's clipboard left alone.
    await evaluated('window.plumCopied = []; Object.defineProperty(navigator, "clipboard", {configurable: true, value: {writeText: (text) => { window.plumCopied.push(text); return Promise.resolve(); }}}); 0');
    try {
      await click(+m[1], +m[2]);
      await type('x');
      const mac = process.platform === 'darwin';
      const held = mac ? {key: 'Meta', code: 'MetaLeft', vk: 91, bit: 4} : {key: 'Control', code: 'ControlLeft', vk: 17, bit: 2};
      const press = (type, k, code, vk, modifiers) =>
          send('Input.dispatchKeyEvent', {type, key: k, code, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk, modifiers});
      const copy = async (keyName, code, vk) => {
        await press('keyDown', held.key, held.code, held.vk, held.bit);
        await press('keyDown', keyName, code, vk, held.bit);
        await press('keyUp', keyName, code, vk, held.bit);
        await press('keyUp', held.key, held.code, held.vk, 0);
        await frames();
      };
      await copy('a', 'KeyA', 65);
      await copy('c', 'KeyC', 67);
      const copied = await evaluated('window.plumCopied.join("|")');
      if (copied !== 'int twice(int x) {\n  return 2 * x;\n}') {
        throw new Error(`copied ${JSON.stringify(copied)}`);
      }
      await expectElement('[role=textbox][aria-label="Code to copy"][aria-readonly="true"]', 'the field for screen readers', 10000);
    } finally {
      await evaluated('delete navigator.clipboard; 0');
    }
  });
  await step('the address has the page shown, and Back returns to the one before', async () => {
    const evaluated = async (expression) =>
        (await send('Runtime.evaluate', {expression, returnByValue: true})).result?.result?.value;
    const addressIs = async (wanted) => {
      const hash = await evaluated('location.hash');
      if (hash !== wanted) {
        throw new Error(`the address has ${hash}, not ${wanted}`);
      }
    };
    await click(GalleryTabs.x - (GalleryTabs.w / 2) + 25, GalleryTabs.y - (GalleryTabs.h / 2) + 12);
    await key('ArrowDown', 'ArrowDown', 40, '');
    await expectLine(/sandbox: gallery Drag & drop$/, 'the second page');
    await addressIs('#Drag%20%26%20drop');
    await key('ArrowDown', 'ArrowDown', 40, '');
    await expectLine(/sandbox: gallery Shapes$/, 'the third page');
    await addressIs('#Shapes');
    lines.length = 0;
    await evaluated('history.back(); 0');
    await expectLine(/sandbox: gallery at Drag & drop$/, 'Back');
    await expectElement('[role=tab][aria-label="Drag & drop"][aria-selected="true"]', 'the tab before', 10000);
    await evaluated('history.forward(); 0');
    await expectLine(/sandbox: gallery at Shapes$/, 'Forward');
    // Edited by the user; what is no valid address changes nothing.
    await evaluated('location.hash = "#%E0%A4%A"; 0');
    await frames();
    await evaluated('location.hash = "#Text"; 0');
    await expectLine(/sandbox: gallery at Text$/, 'an edited address');
  });
  await step('a middle click on a closable tab closes it', async () => {
    // The first tab of the Gallery's vertical bar.
    const at = [GalleryTabs.x - (GalleryTabs.w / 2) + 25, GalleryTabs.y - (GalleryTabs.h / 2) + 12];
    await move(...at);
    for (const [type, held] of [['mousePressed', 4], ['mouseReleased', 0]]) {
      await send('Input.dispatchMouseEvent', { type, x: at[0], y: at[1], button: 'middle', buttons: held, clickCount: 1 });
      await frames(2);
    }
    await expectLine(/sandbox: gallery closed Scrolling/, 'the tab closed');
  });
  await step('files are dropped, chosen and saved', async () => {
    const anchorOf = async (name) => {
      const m = await expectLine(new RegExp(`sandbox: anchor ${name} (\\S+) (\\S+) (\\S+) (\\S+)`), `anchor ${name}`);
      return { x: +m[1], y: +m[2] };
    };
    const evaluate = async (expression) => {
      const { result } = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true });
      if (result.exceptionDetails) {
        throw new Error(result.exceptionDetails.exception?.description ?? result.exceptionDetails.text);
      }
      return result.result.value;
    };
    const folder = fs.mkdtempSync(`${os.tmpdir()}/plum-files-`);
    try {
      await click(FilesButton.x, FilesButton.y);
      const pictures = await anchorOf('DropPictures');
      const several = await anchorOf('FilesPictures');
      const save = await anchorOf('FilesSave');
      const noFolder = await anchorOf('FilesFolder');
      const close = await anchorOf('FilesClose');
      // Twice the same name: both arrive.
      await evaluate(`{
        const data = new DataTransfer();
        for (const [name, text] of [['a \u65E5.png', 'one'], ['a \u65E5.png', 'two'], ['b.txt', 'three']]) {
          data.items.add(new File([text], name));
        }
        const at = { bubbles: true, cancelable: true, dataTransfer: data, clientX: ${pictures.x}, clientY: ${pictures.y} };
        const canvas = document.querySelector('canvas');
        if (canvas.dispatchEvent(new DragEvent('dragover', at))) {
          throw new Error('the page refuses files');
        }
        canvas.dispatchEvent(new DragEvent('drop', at));
      }`);
      await expectLine(/sandbox: files dropped a \u65E5\.png, a \u65E5\.png without b\.txt$/, 'files dropped');

      // The browser's dialog itself is not shown: its answer is given to the page.
      await send('Page.setInterceptFileChooserDialog', { enabled: true });
      const input = "document.getElementById('plum-file-input')";
      const opened = async () => {
        await click(several.x, several.y);
        await expectElement('#plum-file-input', 'the file dialog');
      };
      await opened();
      if (await evaluate(`${input}.accept + ' ' + ${input}.multiple`) !== '.png,.jpg,.jpeg,.png true') {
        throw new Error('the dialog does not ask for several pictures');
      }
      const chosen = ['c.png', 'd.jpg'].map((name) => `${folder}/${name}`);
      chosen.forEach((file) => fs.writeFileSync(file, 'x'));
      const { result } = await send('Runtime.evaluate', { expression: input });
      await send('DOM.setFileInputFiles', { files: chosen, objectId: result.result.objectId });
      await expectLine(/sandbox: files pictures c\.png, d\.jpg$/, 'files chosen');
      await opened();
      await evaluate(`${input}.dispatchEvent(new Event('cancel'))`);
      await expectLine(/sandbox: files pictures cancelled$/, 'the dialog cancelled');
      await send('Page.setInterceptFileChooserDialog', { enabled: false });

      await send('Browser.setDownloadBehavior', { behavior: 'allow', downloadPath: folder });
      await click(save.x, save.y);
      await expectLine(/sandbox: files save status\.txt$/, 'a file saved');
      for (let i = 0; i < 100 && !fs.existsSync(`${folder}/status.txt`); ++i) {
        await sleep(100);
      }
      if (fs.readFileSync(`${folder}/status.txt`, 'utf8') !== 'Cancelled.') {
        throw new Error('the download is not what was written');
      }
      await click(noFolder.x, noFolder.y);
      await expectLine(/sandbox: files folder unavailable: /, 'no folders');
      await shoot('files');
      await click(close.x, close.y);
      await expectLine(/sandbox: files window closed$/, 'the window closed');
    } finally {
      fs.rmSync(folder, { recursive: true, force: true });
    }
  });
  await step('keys go by their character and keep their place; a gamepad works the UI', async () => {
    const anchorOf = async (name) => {
      const m = await expectLine(new RegExp(`sandbox: anchor ${name} (\\S+) (\\S+) (\\S+) (\\S+)`), `anchor ${name}`);
      return {x: +m[1], y: +m[2]};
    };
    await click(KeysOpen.x, KeysOpen.y);
    const five = await anchorOf('KeysPad5');
    const close = await anchorOf('KeysClose');
    await key('z', 'KeyY', 90, 'z');  // a German keyboard
    await expectLine(/sandbox: key Z at the place of Y$/, 'the key Z where a US keyboard has Y');
    await click(five.x, five.y);
    await expectLine(/sandbox: pad 5$/, 'button 5 clicked');
    // A made-up gamepad: the page asks the browser for its state each frame.
    const hold = async (button) => {
      await send('Runtime.evaluate', {expression: `
        document.hasFocus = () => true;
        navigator.getGamepads = () => [{ index: 0, id: 'Test pad', connected: true, mapping: 'standard', axes: [0, 0, 0, 0],
          buttons: Array.from({ length: 17 }, (_, i) => ({ pressed: i === ${button}, value: i === ${button} ? 1 : 0 })) }];`});
      await frames();
    };
    try {
      await hold(-1);
      await expectLine(/sandbox: gamepad 1: connected$/, 'the gamepad noticed');
      await hold(14);
      await expectLine(/sandbox: gamepad 1: D-pad left$/, 'the D-pad');
      await hold(-1);
      await hold(0);
      await expectLine(/sandbox: pad 4$/, 'the button to the left pressed by A');
      await hold(-1);
    } finally {
      await send('Runtime.evaluate', {expression: 'delete navigator.getGamepads; delete document.hasFocus;'});
      await frames();
    }
    await click(close.x, close.y);
    await expectLine(/sandbox: keys window closed$/, 'the window closed');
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
    // before left; the Tree tab is still selected from the tabs' step.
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
    await pause(2000);  // changes are written up to a second later
    await send('Runtime.evaluate', {expression: 'location.hash = "#Paths"; 0'});
    await frames();
    lines.length = 0;
    await send('Page.reload');
    await expectLine(/sandbox: settings now: sound off, vsync on, detail High/, 'the saved settings', 60000);
    await expectElement('[role=tab][aria-label="Tree"][aria-selected="true"]', 'the saved tab', 30000);
    await expectElement('[role=tab][aria-label="Paths"][aria-selected="true"]', 'the address\'s page', 10000);
  });
}

await pause(300);
await shoot();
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
