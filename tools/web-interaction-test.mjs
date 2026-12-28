// SPDX-License-Identifier: MPL-2.0
// Drives the web sandbox in headless Chromium in real time over the DevTools protocol and
// checks what the engine reports on the console ("sandbox: ..." lines, see
// sandbox/sandbox.hpp): clicks (including one shorter than a frame), typing into a text
// field, reordering list rows by drag and drop, and dragging the layout panel. Fails on
// uncaught page errors. Only what needs a real page: what the controls themselves do is
// tested natively, in milliseconds (tests/sandbox_test.cpp).
//
//   node tools/web-interaction-test.mjs <devtools-port> <page-url> <screenshot.png>
// (tools/web-interaction-test.sh starts the server and Chromium.)
import fs from 'node:fs';
import os from 'node:os';

import {
  click, doubleClick, down, drag, expectElement, expectLine, fingerTap, finish, frames, key, latestLine,
  lines, move, noPointer, pause, results, rightClick, send, shiftTab, shoot, sleep, step, tap, touch, type, up, url,
  wheel,
} from './web-page-driver.mjs';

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
    await key('Tab', 'Tab', 9, '');  // Move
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
    for (let i = 0; i < 14; i++) {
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
    // Its grip (it is at the page's bottom, so to the right only), and back again.
    const corner = await anchorOf('InspectorGrip');
    await drag([corner.x, corner.y], [corner.x + 90, corner.y]);
    await expectLine(/sandbox: inspector size 850 680/, 'the window dragged wider');
    await pause(300);
    await shoot('window-grip');
    await drag([corner.x + 90, corner.y], [corner.x, corner.y]);
    await expectLine(/sandbox: inspector size 760 680/, 'and back');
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
    // Scrolls the detail panel until the gap's field is in it, and says where. Notch by notch:
    // one is a step of the wheel in Chromium on Linux and two on the Mac.
    const gapInView = async () => {
      for (let notch = 0; notch < 20; ++notch) {
        await pause(700);  // the scrolling glides
        const line = lines.filter((l) => /sandbox: anchor InspectorGap /.test(l)).at(-1);
        if (line !== undefined) {  // else where it was: reported when it moves
          [below.x, below.y] = line.match(/InspectorGap (\S+) (\S+)/).slice(1).map(Number);
        }
        if (below.y >= positionX.y && below.y <= positionX.y + 180) {
          return [below.x, below.y];
        }
        await wheel(below.x, positionX.y + 60, below.y < positionX.y ? -100 : 100);
      }
      throw new Error('the detail panel did not scroll to the gap');
    };
    await click(...await gapInView());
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
    await click(...await gapInView());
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
    // The render view below the lists shows the panel (the selection) on its own:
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
    // By keys: the list may have scrolled, so the folder is not where it was. Left goes from the
    // font to its folder, and again closes that.
    await key('ArrowLeft', 'ArrowLeft', 37, '');
    await expectLine(/sandbox: inspector asset fonts$/, 'back to the fonts folder');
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
    // The page itself lets go of the button after two frames: released from here, it was held for
    // as long as a busy machine took, and after 0.4 s the D-pad moved the focus once more.
    const press = async (button) => {
      await send('Runtime.evaluate', {expression: `{
        let left = 2;
        const count = () => { if (--left > 0) requestAnimationFrame(count); };
        requestAnimationFrame(count);
        document.hasFocus = () => true;
        navigator.getGamepads = () => [{ index: 0, id: 'Test pad', connected: true, mapping: 'standard', axes: [0, 0, 0, 0],
          buttons: Array.from({ length: 17 }, (_, i) => ({ pressed: left > 0 && i === ${button}, value: left > 0 && i === ${button} ? 1 : 0 })) }];
      }`});
      await frames(5);
    };
    try {
      await press(-1);
      await expectLine(/sandbox: gamepad 1: connected$/, 'the gamepad noticed');
      await press(14);
      await expectLine(/sandbox: gamepad 1: D-pad left$/, 'the D-pad');
      await press(0);
      await expectLine(/sandbox: pad 4$/, 'the button to the left pressed by A');
    } finally {
      await send('Runtime.evaluate', {expression: 'delete navigator.getGamepads; delete document.hasFocus;'});
      await frames();
    }
    await click(close.x, close.y);
    await expectLine(/sandbox: keys window closed$/, 'the window closed');
  });
  await step('dragging the header moves the panel by the same distance', async () => {
    // Beside its close button, where that is now: the Inspector's steps widened the panel for a
    // moment, which moved it, by more or less with how far a turn of the wheel zooms here.
    const { result } = await send('Runtime.evaluate', { returnByValue: true, expression: `(() => {
      const at = document.querySelector('[aria-description="Hide the panel"]').getBoundingClientRect();
      return [at.left - 30, at.top + at.height / 2];
    })()` });
    const [x, y] = result.result.value;
    await drag([x, y], [x - 300, y - 150]);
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

  // ---- Fingers and the keyboard on the screen ---------------------------------------------
  // The page's viewport is a made-up one that the test makes smaller, as a keyboard does. What such
  // a keyboard types changes the element without keys: execCommand does so, too.
  const evaluate = async (expression) => {
    const { result } = await send('Runtime.evaluate', { expression, returnByValue: true });
    if (result.exceptionDetails) throw new Error(result.exceptionDetails.exception?.description ?? expression);
    return result.result.value;
  };
  const named = {};
  // Afresh: the steps before closed tabs and moved windows, which the settings keep.
  await send('Page.addScriptToEvaluateOnNewDocument', { source: 'localStorage.clear()' });
  lines.length = 0;
  await send('Page.reload');
  await send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
  noPointer();
  await step('a tap on a text field opens the keyboard while the finger lifts', async () => {
    for (const name of ['NameField', 'PINField', 'OK', 'GalleryZoomPad']) {
      const at = await latestLine(new RegExp(`sandbox: anchor ${name} (\\S+) (\\S+) (\\S+) (\\S+)`), `anchor ${name}`);
      named[name] = [+at[1], +at[2]];
    }
    await evaluate(`{
      const view = new EventTarget();
      Object.assign(view, { width: innerWidth, height: innerHeight, scale: 1, offsetTop: 0, offsetLeft: 0 });
      Object.defineProperty(window, 'visualViewport', { value: view });
      window.keyboard = (height) => { view.height = innerHeight - height; view.dispatchEvent(new Event('resize')); };
      window.focused = [];
      window.addEventListener('focus', (e) => { if (e.target.id) focused.push(e.target.id); }, true);
      window.addEventListener('touchend', () => { window.atLift = document.activeElement.id; });
    } 0`);
    await fingerTap(...named.OK);
    await expectLine(/sandbox: OK clicked/, 'a tap on a button');
    if ((await evaluate('atLift')) === 'plum-text-input') throw new Error('a button opened the keyboard');
    await fingerTap(...named.NameField);
    if ((await evaluate('atLift')) !== 'plum-text-input') throw new Error(`the focus was in "${await evaluate('atLift')}"`);
    if ((await evaluate('document.activeElement.id')) !== 'plum-text-input') throw new Error('the field lost it again');
  });
  await step('a keyboard without keys types, deletes, corrects and submits', async () => {
    await key('End', 'End', 35, '');
    await evaluate(`document.execCommand('insertText', false, 'fone'); 0`);
    await evaluate(`document.execCommand('delete'); document.execCommand('delete'); 0`);
    // An autocorrection of what stands before the caret.
    await evaluate(`{
      const el = document.activeElement;
      el.value = el.value.slice(0, -1) + 'ine';
      el.dispatchEvent(new InputEvent('input', { inputType: 'insertReplacementText', data: 'ine' }));
    } 0`);
    await send('Input.imeSetComposition', { text: 'da', selectionStart: 2, selectionEnd: 2 });
    await frames();
    await send('Input.imeSetComposition', { text: 'day', selectionStart: 3, selectionEnd: 3 });
    await expectLine(/sandbox: composing "day"/, 'a word being typed');
    await send('Input.insertText', { text: 'day' });
    await frames();
    await evaluate(`document.execCommand('insertLineBreak'); 0`);
    const [, text] = await expectLine(/sandbox: Name submitted "(.*)"/, 'submit');
    if (!text.endsWith('fineday')) throw new Error(`submitted "${text}"`);
    await key('Backspace', 'Backspace', 8, '');  // one that sends keys, too
    await key('Enter', 'Enter', 13, '\r');
    const [, shorter] = await expectLine(/sandbox: Name submitted "(.*)"/, 'submit by a key');
    if (shorter !== text.slice(0, -1)) throw new Error(`Backspace and Enter made "${shorter}" of "${text}"`);
    await frames();
    if (lines.some((line) => line.includes('Name submitted'))) throw new Error('one Enter submitted twice');
  });
  await step('the canvas moves up for the keyboard, keeps its size, and comes back', async () => {
    const [, y] = named.NameField;
    const canvas = () => evaluate(`(() => { const r = document.getElementById('canvas').getBoundingClientRect(); return [r.top, r.height]; })()`);
    const [, height] = await canvas();
    const copy = () => evaluate(`document.querySelector('[role=textbox]').getBoundingClientRect().top`);
    const copyBefore = await copy();
    await evaluate(`keyboard(innerHeight - ${Math.round(y - 40)}); focused.length = 0; 0`);
    await frames();
    const [top, held] = await canvas();
    if (held !== height) throw new Error(`the canvas is ${held} high instead of ${height}`);
    if (!(top <= -40 && top > -120)) throw new Error(`the canvas is at ${top}`);
    if (Math.abs((await copy()) - copyBefore - top) > 1) throw new Error(`the copy for screen readers went from ${copyBefore} to ${await copy()}`);
    await fingerTap(named.NameField[0], y + top);
    if ((await evaluate('focused.length')) !== 0) throw new Error('a tap into the field closed the keyboard for a moment');
    await evaluate('keyboard(0); 0');
    await frames();
    if ((await canvas())[0] !== 0) throw new Error('the canvas did not come back');
    // The user closed it: a tap brings it back, for which the element gets the focus once more.
    await fingerTap(...named.NameField);
    if ((await evaluate('focused.join()')) !== 'plum-text-input') throw new Error(`focused: ${await evaluate('focused.join()')}`);
  });
  await step('a long press opens a context menu, and lifting chooses nothing', async () => {
    const at = await latestLine(/sandbox: anchor row3 (\S+) (\S+) (\S+) (\S+)/, 'anchor row3');
    lines.length = 0;
    await touch('touchStart', [+at[1], +at[2]]);
    await expectElement('[role=menu]', 'the menu while the finger rests');
    await touch('touchEnd');
    await frames();
    if (lines.some((line) => line.includes('menu '))) throw new Error('lifting chose an item');
    const item = await evaluate(`(() => {
      const box = [...document.querySelectorAll('[role=menuitem]')].find((e) => e.getAttribute('aria-label') === 'Move to bottom').getBoundingClientRect();
      return [box.left + box.width / 2, box.top + box.height / 2];
    })()`);
    await fingerTap(...item);
    await expectLine(/sandbox: menu Move to bottom on Row \d+/, 'the item');
  });
  await step('two fingers zoom and pan a canvas, and press nothing', async () => {
    await evaluate('location.hash = "#Scrolling"; 0');
    await frames();
    const [x, y] = named.GalleryZoomPad;
    lines.length = 0;
    if ((await evaluate('document.activeElement.id')) !== 'plum-text-input') throw new Error('the field lost the focus');
    await fingerTap(x, y);
    if ((await evaluate('document.activeElement.id')) === 'plum-text-input') throw new Error('a press beside the field leaves the keyboard');
    lines.length = 0;
    // The second finger at once: one that rests for 0.35 s, a few slow frames, opens the menu.
    await touch('touchStart', [x - 20, y]);
    await touch('touchStart', [x - 20, y], [x + 20, y]);
    for (let i = 1; i <= 8; ++i) {
      await touch('touchMove', [x - 20 - (i * 5), y], [x + 20 + (i * 5), y]);
      await frames(1);
    }
    await frames();
    const zoomed = lines.filter((line) => /zoom pad \d+%/.test(line)).map((line) => +line.match(/(\d+)%/)[1]);
    if (zoomed.length < 2 || zoomed.at(-1) <= zoomed[0]) throw new Error(`zoomed to ${zoomed}`);
    if (lines.some((line) => line.includes('panned'))) throw new Error('spreading the fingers panned');
    for (let i = 1; i <= 6; ++i) {
      await touch('touchMove', [x - 60 + (i * 5), y], [x + 60 + (i * 5), y]);
      await frames(1);
    }
    await expectLine(/sandbox: zoom pad panned/, 'both moved');
    await touch('touchEnd', [x - 30, y]);
    await touch('touchEnd');
    await frames();
    const scale = await evaluate('devicePixelRatio + "/" + innerWidth');
    if (scale !== '1/1280') throw new Error(`the page zoomed itself: ${scale}`);
  });
  await step('a password has an element of its own that keeps nothing of it', async () => {
    await fingerTap(...named.NameField);
    await send('Input.imeSetComposition', { text: 'ok', selectionStart: 2, selectionEnd: 2 });  // left unfinished
    await frames();
    // The frame that sees the finger come down gives the field the focus already.
    await evaluate(`keyboard(innerHeight - ${Math.round(named.PINField[1] + 12)}); 0`);
    const top = await evaluate(`document.getElementById('canvas').getBoundingClientRect().top`);
    await fingerTap(named.PINField[0], named.PINField[1] + top);
    if ((await evaluate('atLift')) !== 'plum-password-input') throw new Error(`the focus was in "${await evaluate('atLift')}"`);
    await evaluate(`document.execCommand('insertText', false, '1234'); document.execCommand('delete'); 0`);
    const inPage = await evaluate(`[document.activeElement.value, ...[...document.querySelectorAll('[role=textbox]')].map((e) => e.textContent)].join()`);
    if (/123/.test(inPage)) throw new Error('the PIN is in the page');
    await frames();
    // Chrome's execCommand has none for an <input>.
    await evaluate(`document.activeElement.dispatchEvent(new InputEvent('beforeinput', { inputType: 'insertLineBreak', cancelable: true })); 0`);
    await expectLine(/sandbox: PIN submitted "123"$/, 'submit');
    if ((await evaluate('document.activeElement.id')) !== 'plum-password-input') throw new Error('the password field lost the focus');
    await evaluate('keyboard(0); 0');
    await frames();
    await fingerTap(...named.NameField);
    await key('Enter', 'Enter', 13, '\r');
    const [, name] = await expectLine(/sandbox: Name submitted "(.*)"/, 'submit of the field left while composing');
    if (name.split('ok').length !== 2) throw new Error(`the unfinished word made it "${name}"`);
    await fingerTap(...named.OK);
    if (/^plum-(text|password)-input$/.test(await evaluate('document.activeElement.id'))) throw new Error('the keyboard stays without a field');
  });
}

await finish();
