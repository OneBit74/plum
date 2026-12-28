// SPDX-License-Identifier: MPL-2.0
// Drives the tutorial in a browser as a reader does: opens lessons, runs an example, copies
// code, goes back, returns later; then with a finger on a phone. Finds things where the page's
// copy for screen readers has them. What a lesson says and its examples do is tested natively
// (tests/tutorial_test.cpp).
//
//   node tools/web-tutorial-test.mjs <devtools-port> <page-url> <screenshot.png>
// (tools/web-interaction-test.sh starts the server and the browser.)
import {
  click, expectElement, expectLine, finish, frames, key, noPointer, pause, results, send, shoot, sleep, step, type, url, wheel,
} from './web-page-driver.mjs';

const evaluate = async (expression) => {
  const { result } = await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true });
  if (result?.exceptionDetails) {
    throw new Error(result.exceptionDetails.exception?.description ?? result.exceptionDetails.text);
  }
  return result?.result?.value;
};
// Where the element is on the page: its middle, once it stopped moving.
async function place(selector, what) {
  await expectElement(selector, what);
  const now = () => evaluate(`(() => {
    const r = document.querySelector(${JSON.stringify(selector)})?.getBoundingClientRect();
    return r && { x: r.x + r.width / 2, y: r.y + r.height / 2, w: r.width, h: r.height };
  })()`);
  let last = await now();
  for (let i = 0; i < 100; ++i) {
    await sleep(60);
    await frames(2);
    const next = await now();
    if (last && next && next.x === last.x && next.y === last.y) {
      return next;
    }
    last = next;
  }
  throw new Error(`${what} does not stop moving`);
}
const button = (name) => `[role=button][aria-label="${name}"]`;
async function until(what, expression, timeoutMs = 10000) {
  const deadline = Date.now() + timeoutMs;
  while (!(await evaluate(expression))) {
    if (Date.now() > deadline) {
      throw new Error(`${what}: not so after ${timeoutMs / 1000} s: ${expression}`);
    }
    await sleep(50);
  }
}
const shows = (title) => expectElement(`[role=heading][aria-label="${title}"], [role=heading]:not([aria-label])`, title)
    .then(() => until(`the lesson "${title}"`, `[...document.querySelectorAll('[role=heading]')].some((h) => (h.getAttribute('aria-label') ?? h.textContent) === ${JSON.stringify(title)})`));
const says = (text) => until(`the text "${text}"`, `[...document.querySelectorAll('[id^=plum-a11y-]')].some((e) => e.textContent === ${JSON.stringify(text)})`);
const inView = (name) => evaluate(`(() => {
  const r = document.querySelector(${JSON.stringify(button(name))})?.getBoundingClientRect();
  return !!r && r.y > 60 && r.bottom < innerHeight - 20;
})()`);
const address = (fragment) => until(`the address ${fragment}`, `location.hash === ${JSON.stringify(fragment)}`);
const started = async () => {
  await expectLine(/renderer: bgfx backend/, 'bgfx start', 60000);
  await until('the loading page goes', `document.getElementById('loading').hidden`);
};

await send('Browser.grantPermissions', { permissions: ['clipboardReadWrite', 'clipboardSanitizedWrite'] });
await send('Page.navigate', { url });

await step('the tutorial starts with the first lesson', async () => {
  await started();
  await shows('What a UI is');
  await address('#01-what-a-ui-is');
});

if (results.every((r) => r.startsWith('PASS'))) {
  await step('a click in the list opens a lesson, and Back returns', async () => {
    const second = await place(button('2.  Your first window'), 'lesson 2 in the list');
    await click(second.x, second.y);
    await shows('Your first window');
    await address('#02-first-window');
    await evaluate('history.back()');
    await shows('What a UI is');
    await address('#01-what-a-ui-is');
  });
  await step('Copy puts the code on the clipboard', async () => {
    await evaluate(`location.hash = '#02-first-window'`);
    await shows('Your first window');
    await send('Page.bringToFront');
    const copy = await place(button('Copy'), 'the first Copy button');
    await click(copy.x, copy.y);
    await expectElement(button('Copied'), 'the button says so');
    // Reading needs the page's focus, which a window at the screen's edge may lack.
    const text = await evaluate(`document.hasFocus() ? navigator.clipboard.readText() : null`);
    if (text === null) {
      console.log('note: the page has no focus: the clipboard was not read');
    } else if (!text.startsWith('experimental-features')) {
      throw new Error(`the clipboard has "${text.slice(0, 60)}"`);
    }
  });
  await step('the wheel scrolls to a running example, which works', async () => {
    await evaluate(`location.hash = '#01-what-a-ui-is'`);
    await shows('What a UI is');
    await send('Page.bringToFront');
    await frames();
    for (let i = 0; i < 60 && !(await inView('Click me')); ++i) {
      await wheel(700, 400, 300);
      await pause(120);
    }
    const counter = await place(button('Click me'), 'the counter');
    await click(counter.x, counter.y);
    await says('Clicked 1 times');
  });
  await step('a lesson opened by its address is the one that shows, also after a reload', async () => {
    await evaluate(`location.hash = '#05-layout'`);
    await shows('Layout');
    await pause(1500);
    await send('Page.reload');
    await started();
    await shows('Layout');
    await address('#05-layout');
  });
  await step('Ctrl+F (Cmd+F on a Mac) finds words in all lessons, instead of the browser', async () => {
    await evaluate(`location.hash = '#01-what-a-ui-is'`);
    await shows('What a UI is');
    await evaluate(`window.addEventListener('keydown', (e) => { if (e.key === 'f' && (e.ctrlKey || e.metaKey)) window.findKept = e.defaultPrevented; })`);
    const mac = await evaluate(`/mac/i.test(navigator.userAgentData?.platform || navigator.platform)`);
    const [name, code, vk, held] = mac ? ['Meta', 'MetaLeft', 91, 4] : ['Control', 'ControlLeft', 17, 2];
    const press = (type, k, c, v, modifiers) =>
      send('Input.dispatchKeyEvent', { type, key: k, code: c, windowsVirtualKeyCode: v, nativeVirtualKeyCode: v, modifiers });
    await press('rawKeyDown', name, code, vk, held);
    await press('rawKeyDown', 'f', 'KeyF', 70, held);
    await press('keyUp', 'f', 'KeyF', 70, held);
    await press('keyUp', name, code, vk, 0);
    await place(button('Next match'), 'the find bar');
    if (!(await evaluate('window.findKept'))) throw new Error('the browser would open its search too');
    await type('undostack');
    await until('matches', `[...document.querySelectorAll('[id^=plum-a11y-]')].some((e) => /^\\d+ found$/.test(e.textContent))`);
    await key('Enter', 'Enter', 13, '\r');
    await until('another lesson', `location.hash !== '#01-what-a-ui-is'`);
    await until('the first match', `[...document.querySelectorAll('[id^=plum-a11y-]')].some((e) => /^\\d+ of \\d+$/.test(e.textContent))`);
    await pause(600);
    await shoot('find');
    await key('Escape', 'Escape', 27);
    await until('the bar goes', `!document.querySelector(${JSON.stringify(button('Next match'))})`);
  });
  await step('nothing is left of the loading page, and the text stays readable without it', async () => {
    const link = await evaluate(`document.querySelector('#loading a').href`);
    if (!link.endsWith('/tutorial/lessons/01-what-a-ui-is.md')) throw new Error(link);
  });

  // ---- A phone ---------------------------------------------------------------------------
  await send('Emulation.setDeviceMetricsOverride', { width: 390, height: 780, deviceScaleFactor: 2, mobile: true });
  await send('Emulation.setTouchEmulationEnabled', { enabled: true });
  noPointer();
  const touch = (type, x, y) => send('Input.dispatchTouchEvent', { type, touchPoints: type === 'touchEnd' ? [] : [{ x, y }] });
  const tap = async (x, y) => { await touch('touchStart', x, y); await touch('touchEnd'); await frames(); };
  const top = () => evaluate(`document.querySelector('[role=heading]').getBoundingClientRect().y`);
  // Where the heading comes to rest: a fast swipe glides on for up to two seconds.
  const restingTop = async () => {
    let last = await top();
    for (let i = 0, still = 0; i < 100; ++i) {
      await sleep(60);
      await frames(2);
      const next = await top();
      still = next === last ? still + 1 : 0;
      if (still === 3) return next;
      last = next;
    }
    throw new Error('the lesson does not stop moving');
  };
  const swipe = async (from, to) => {
    await touch('touchStart', from[0], from[1]);
    for (let i = 1; i <= 8; ++i) {
      await touch('touchMove', from[0] + ((to[0] - from[0]) * i) / 8, from[1] + ((to[1] - from[1]) * i) / 8);
      await sleep(16);
    }
    await touch('touchEnd');
  };
  await step('phone: a narrow page has the lessons in a menu, and a tap opens one', async () => {
    await evaluate(`location.hash = '#01-what-a-ui-is'`);
    await send('Page.reload');
    await started();
    await shows('What a UI is');
    await pause(300);
    await shoot('phone-first');
    const menu = await place('[role=combobox][aria-label="Lesson"]', 'the menu of lessons');
    await tap(menu.x, menu.y);
    await expectElement('[role=option]', 'the lessons');
    const options = await evaluate(`[...document.querySelectorAll('[role=option]')].map((o) => o.getAttribute('aria-label') ?? o.textContent)`);
    const index = options.findIndex((o) => o.includes('Entities and components'));
    const third = await place(`[role=option]:nth-of-type(${index + 1})`, 'lesson 3');
    await tap(third.x, third.y);
    await shows('Entities and components');
    await shoot('phone');
  });
  await step('phone: a swipe scrolls the lesson, and neither clicks nor selects', async () => {
    const before = await top();
    const lesson = await evaluate('location.hash');
    await swipe([200, 600], [200, 250]);
    await pause(900);
    const after = await top();
    if (after === undefined || before - after < 250) throw new Error(`the heading went from ${before} to ${after}`);
    await swipe([200, 250], [200, 700]);
    await pause(900);
    if ((await top()) <= after + 250) throw new Error(`the heading came back from ${after} to ${await top()} only`);
    if ((await evaluate('location.hash')) !== lesson) throw new Error('the swipe opened another lesson');
  });
  await step('phone: a slow swipe moves the lesson with the finger, however little', async () => {
    const before = await restingTop();  // the swipe before may still glide
    await touch('touchStart', 200, 400);
    for (let y = 390; y >= 370; y -= 2) {
      await touch('touchMove', 200, y);
      await sleep(30);
    }
    await sleep(150);  // held still before it leaves: the lesson does not go on by itself
    await touch('touchEnd');
    await pause(500);
    const moved = before - (await restingTop());
    // The first 8 pixels decide that it is no tap.
    if (Math.abs(moved - 22) > 2) throw new Error(`30 pixels of the finger moved the lesson by ${moved}`);
  });
  await step('phone: a tap works in a running example', async () => {
    await evaluate(`location.hash = '#01-what-a-ui-is'`);
    await shows('What a UI is');
    for (let i = 0; i < 60 && !(await inView('Click me')); ++i) {
      await swipe([200, 600], [200, 350]);
      await pause(700);
    }
    const counter = await place(button('Click me'), 'the counter');
    await tap(counter.x, counter.y);
    await says('Clicked 1 times');
  });
}

await finish();
