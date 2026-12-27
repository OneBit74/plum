// SPDX-License-Identifier: MPL-2.0
// Drives a page in a browser over the DevTools protocol, in real time: what the browser tests
// share (web-interaction-test.mjs: the sandbox, web-tutorial-test.mjs: the tutorial). Importing
// it connects to the browser and prepares the page; the test then opens `url`, runs its steps
// and calls finish(). Arguments of the test: <devtools-port> <page-url> <screenshot.png>.
// Synthetic DOM events with --virtual-time-budget do not work for this: the page renders no
// frames between them, so frame-polled input never sees them.
import fs from 'node:fs';

export const [port, url, screenshot] = process.argv.slice(2);
export const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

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

export const lines = [];
export const errors = [];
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
export const send = (method, params = {}) =>
  new Promise((resolve) => {
    const id = ++nextId;
    pending.set(id, resolve);
    ws.send(JSON.stringify({ id, method, params }));
  });

// Waits until an element matching `selector` is in the page (the hidden accessibility copy
// of the UI). A popup's element appears in the frame that builds it, and focus requests
// are applied before the next frame's keys, so keys sent after this reach the popup; keys
// sent in the frame that opens it still went to the old focus (slow SwiftShader frames).
export async function expectElement(selector, what, timeoutMs = 10000) {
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
export async function expectLine(pattern, what, timeoutMs = 10000) {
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
export async function frames(count = 3) {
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
export async function pause(ms) {
  await sleep(ms);
  await frames();
}
// For a test that goes on with touches: there is no pointer to bring back after a picture.
export function noPointer() { pointer = null; }
// Saves a picture of the page next to the last one: <screenshot>-<name>.png.
export async function shoot(name) {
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
export const mouse = (type, x, y) => {
  pointer = { x, y };
  return send('Input.dispatchMouseEvent', {
    type, x, y, buttons, clickCount: 1,
    button: type === 'mouseMoved' && buttons === 0 ? 'none' : 'left',
  });
};
export async function move(x, y) { await mouse('mouseMoved', x, y); await frames(2); }
export async function down(x, y) { buttons = 1; await mouse('mousePressed', x, y); await frames(2); }
export async function up(x, y) { buttons = 0; await mouse('mouseReleased', x, y); await frames(2); }
export async function click(x, y) { await move(x, y); await down(x, y); await up(x, y); }
// The wheel at (x, y): `deltaY` < 0 turns it away from the user (as a browser reports it).
// 100 is a mouse's notch, one step; more than 150 scrolls by so many pixels, as a touchpad does.
// `modifiers`: the CDP bits of keys held (2: Ctrl), which must also be down as keys of
// their own (the page tracks modifiers from their key events). The pointer moves there
// first: the page takes the pointer's position from moves, not from wheel events.
export async function wheel(x, y, deltaY, modifiers = 0) {
  await move(x, y);
  await send('Input.dispatchMouseEvent', { type: 'mouseWheel', x, y, deltaX: 0, deltaY, modifiers, buttons: 0 });
  await frames();
}
export async function drag(from, to, steps = 6) {
  await move(from[0], from[1]);
  await down(from[0], from[1]);
  for (let i = 1; i <= steps; ++i) {
    await move(from[0] + ((to[0] - from[0]) * i) / steps, from[1] + ((to[1] - from[1]) * i) / steps);
  }
  await up(to[0], to[1]);
}
export async function rightClick(x, y) {
  await move(x, y);
  await send('Input.dispatchMouseEvent', { type: 'mousePressed', x, y, button: 'right', buttons: 2, clickCount: 1 });
  await send('Input.dispatchMouseEvent', { type: 'mouseReleased', x, y, button: 'right', buttons: 0, clickCount: 1 });
  await frames();
}
// Press and release back to back, before a frame can run in between.
export async function tap(x, y) {
  buttons = 1;
  mouse('mousePressed', x, y);
  buttons = 0;
  await mouse('mouseReleased', x, y);
  await frames();
}
// Two clicks sent at once: they must come within 0.4 s of the engine's clock, which a busy
// machine's frames between them could take. The engine handles all of a frame's buttons in order.
export async function doubleClick(x, y) {
  await move(x, y);
  for (let i = 0; i < 2; ++i) {
    buttons = 1;
    mouse('mousePressed', x, y);
    buttons = 0;
    mouse('mouseReleased', x, y);
  }
  await frames(4);
}
// Fingers, after Emulation.setTouchEmulationEnabled: `points` are the ones that are down then,
// each [x, y].
export const touch = (type, ...points) =>
  send('Input.dispatchTouchEvent', { type, touchPoints: points.map(([x, y], id) => ({ x, y, id })) });
export async function fingerTap(x, y) {
  await touch('touchStart', [x, y]);
  await touch('touchEnd');
  await frames();
}
export async function key(keyName, code, vk, text) {
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: keyName, code, text, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: keyName, code, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk });
  await frames();
}
// Shift+Tab: Shift is held as its own key, as a person presses it.
export async function shiftTab() {
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Shift', code: 'ShiftLeft', windowsVirtualKeyCode: 16, nativeVirtualKeyCode: 16, modifiers: 8 });
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Tab', code: 'Tab', windowsVirtualKeyCode: 9, nativeVirtualKeyCode: 9, modifiers: 8 });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Tab', code: 'Tab', windowsVirtualKeyCode: 9, nativeVirtualKeyCode: 9, modifiers: 8 });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Shift', code: 'ShiftLeft', windowsVirtualKeyCode: 16, nativeVirtualKeyCode: 16 });
  await frames();
}
// Ctrl+Shift+key, each held as its own key, as a person presses them.
export async function ctrlShift(keyName, code, vk) {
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
export async function type(text) {
  for (const ch of text) {
    await key(ch, `Key${ch.toUpperCase()}`, ch.toUpperCase().charCodeAt(0), ch);
  }
}

// The newest console line matching `pattern` (waits for one): for anchors reported again
// after they moved (a page laid out when its tab first shows).
export async function latestLine(pattern, what) {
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

export const results = [];
export async function step(name, body) {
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

// The end of a test: a picture, the results, and the exit code.
export async function finish() {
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
}
