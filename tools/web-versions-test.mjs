// SPDX-License-Identifier: MPL-2.0
// Drives the first page of the web site (tutorial/web/versions.html) with several versions of the
// tutorial in it: the menu, the lesson in the address, and that clicks land where they should in
// the frame below it. tools/web-tutorial-versions.sh runs it; the tutorial itself has its own test.
//
//   node tools/web-versions-test.mjs <devtools-port> <page-url> <screenshot.png>
import { click, finish, send, shoot, sleep, step, url } from './web-page-driver.mjs';

const evaluate = async (expression) =>
  (await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true })).result?.result?.value;
async function until(what, expression, timeoutMs = 60000) {
  const deadline = Date.now() + timeoutMs;
  while (!(await evaluate(`(() => { try { return !!(${expression}); } catch { return false; } })()`))) {
    if (Date.now() > deadline) {
      throw new Error(`${what}: not so after ${timeoutMs / 1000} s: ${expression}`);
    }
    await sleep(100);
  }
}
const versions = await (await fetch(`${url}tutorial/versions.json`)).json();
const inFrame = "document.querySelector('iframe').contentDocument";
const runs = async (version) => {
  await until(`the tutorial of ${version}`, `document.querySelector('iframe').contentWindow.location.pathname.endsWith('/tutorial/${version}/')`);
  await until('its loading page goes', `${inFrame}.getElementById('loading').hidden`);
  await until('the menu shows it', `document.getElementById('version').value === '${version}'`);
};
const address = (fragment) => until(`the address ${fragment}`, `location.hash === '${fragment}'`);

await send('Page.navigate', { url });

await step('the release comes first, and the address has its lesson', async () => {
  await runs(versions[0]);
  await address('#01-what-a-ui-is');
  await shoot('first');
});
await step('a click in the frame opens a lesson, Back returns', async () => {
  const lesson = `${inFrame}.querySelector('[role=button][aria-label="2.  Your first window"]')`;
  await until('lesson 2 in the list', lesson);
  await sleep(500);
  const at = await evaluate(`(() => { const f = document.querySelector('iframe').getBoundingClientRect(), r = ${lesson}.getBoundingClientRect();
    return { x: f.x + r.x + r.width / 2, y: f.y + r.y + r.height / 2 }; })()`);
  await click(at.x, at.y);
  await address('#02-first-window');
  await evaluate('history.back()');
  await address('#01-what-a-ui-is');
});
await step('a link to a lesson opens it', async () => {
  await send('Page.navigate', { url: 'about:blank' });
  await send('Page.navigate', { url: `${url}#05-layout` });
  await runs(versions[0]);
  await until('the lesson in the frame', "document.querySelector('iframe').contentWindow.location.hash === '#05-layout'");
  await address('#05-layout');
});
await step('the menu changes the version and keeps the lesson, Back returns to the one before', async () => {
  await evaluate("(() => { const s = document.getElementById('version'); s.value = 'main'; s.dispatchEvent(new Event('change')); })()");
  await runs('main');
  await address('#05-layout');
  await until('the note', "document.getElementById('note').textContent !== ''");
  await shoot('main');
  await evaluate('history.back()');
  await runs(versions[0]);
  await address('#05-layout');
});
await finish();
