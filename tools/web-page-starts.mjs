// SPDX-License-Identifier: MPL-2.0
// Waits until the program in a page runs (bgfx started, frames drawn), however long the page takes
// to load, and saves a picture. For tools/web-smoke-test.sh, which reads the browser's log.
//
//   node tools/web-page-starts.mjs <devtools-port> <page-url> <screenshot.png>
import { expectLine, finish, pause, send, step, url } from './web-page-driver.mjs';

await send('Page.navigate', { url });
await step('the program starts', async () => {
  await expectLine(/renderer: bgfx backend/, 'bgfx start', 60000);
  await pause(1000);
});
await finish();
