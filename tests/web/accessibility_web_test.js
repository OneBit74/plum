// SPDX-License-Identifier: MPL-2.0
// The browser side of accessibility (plum/accessibility/src/accessibility_web.js) against
// a minimal fake DOM: elements, attributes, positions, order, removal, focus in both
// directions and screen-reader clicks. Run: node tests/web/accessibility_web_test.js
// (CI's web job; the real page is checked by tools/web-interaction-test.mjs).
const assert = require('assert');
const path = require('path');
class El {
  constructor() { this.attrs = {}; this.children = []; this.parent = null; this.dataset = {}; this.style = {cssText: ''}; this.listeners = {}; this.textContent = ''; }
  setAttribute(k, v) { this.attrs[k] = v; } removeAttribute(k) { delete this.attrs[k]; } hasAttribute(k) { return k in this.attrs; }
  getAttribute(k) { return this.attrs[k]; }
  addEventListener(t, f) { (this.listeners[t] ??= []).push(f); }
  fire(t) { for (const f of this.listeners[t] || []) f({preventDefault() {}}); }
  appendChild(c) { return this.insertBefore(c, null); }
  insertBefore(c, ref) { if (c.parent) c.remove(); const i = ref ? this.children.indexOf(ref) : this.children.length; this.children.splice(i, 0, c); c.parent = this; return c; }
  remove() { if (this.contains(document.activeElement)) document.activeElement = null; if (this.parent) { this.parent.children.splice(this.parent.children.indexOf(this), 1); this.parent = null; } }
  contains(e) { for (; e; e = e.parent) if (e === this) return true; return false; }
  focus() { if (document.activeElement && document.activeElement !== this) document.activeElement.fire('blur'); document.activeElement = this; this.fire('focus'); }
  blur() { document.activeElement = null; }
}
global.document = { createElement: () => new El(), body: new El(), title: 'Page', activeElement: null, input: null, getElementById(id) { return id === 'plum-text-input' ? this.input : null; } };
global.addToLibrary = (o) => { global.lib = o; };
require(path.join(__dirname, '../../plum/accessibility/src/accessibility_web.js'));
const a = lib.$engineA11y;
const node = (id, role, name, children = [], extra = {}) => ({id, role, name, value: '', description: '', placeholder: '', bounds: [1, 2, 11, 22], children, ...extra});
a.apply({focus: 0, nodes: [node(0, 'Window', '', [5]), node(5, 'Group', 'Settings', [6, 7]),
  node(6, 'CheckBox', 'Sound', [], {checked: true, focusable: true}), node(7, 'Label', 'Hello')]});
const root = document.body.children[0];
assert.equal(root.attrs['aria-label'], 'Page');
const group = root.children[0];
assert.equal(group.attrs.role, 'group'); assert.equal(group.attrs['aria-label'], 'Settings');
const [box, label] = group.children;
assert.equal(box.attrs.role, 'checkbox'); assert.equal(box.attrs['aria-checked'], 'true'); assert.equal(box.attrs.tabindex, '-1');
assert.equal(box.style.left, '1px'); assert.equal(box.style.width, '10px');
assert.equal(label.textContent, 'Hello'); assert.equal(label.attrs.role, undefined);
// Engine focus -> DOM focus, no action back.
a.apply({focus: 6, nodes: []});
assert.equal(document.activeElement, box); assert.deepEqual(a.actions, []);
// Screen reader click and focus -> actions.
box.fire('click'); label.fire('focus');
assert.deepEqual(a.actions, ['c 6', 'f 7']); a.actions = [];
// Unchecked: attribute changes; removal of the label; a new child appended in order.
a.apply({focus: 6, nodes: [node(6, 'CheckBox', 'Sound', [], {checked: false, focusable: true}), node(5, 'Group', 'Settings', [8, 6]), node(8, 'Button', 'OK', [], {focusable: true})]});
assert.equal(box.attrs['aria-checked'], 'false');
assert.deepEqual(group.children.map((c) => c.dataset.engineNode), ['8', '6']);
assert.ok(!a.nodes.has(7));
// A tree item: role, level, expanded and selected state.
a.apply({focus: 6, nodes: [node(5, 'Group', 'Settings', [8, 6, 9]),
  node(9, 'TreeItem', 'src', [], {level: 2, expanded: true, selected: false, focusable: true})]});
const item = group.children[2];
assert.equal(item.attrs.role, 'treeitem'); assert.equal(item.attrs['aria-level'], '2');
assert.equal(item.attrs['aria-expanded'], 'true'); assert.equal(item.attrs['aria-selected'], 'false');
// Its shortcuts are the engine's, not also the browser's (Alt+ArrowLeft goes back); other keys stay.
a.apply({focus: 6, nodes: [node(9, 'TreeItem', 'src', [], {level: 2, expanded: true, focusable: true, keyShortcuts: 'Alt+ArrowUp Alt+ArrowLeft'})]});
assert.equal(item.attrs['aria-keyshortcuts'], 'Alt+ArrowUp Alt+ArrowLeft');
const taken = (keys, target = item) => { let t = false; for (const f of item.listeners.keydown) f({ctrlKey: false, altKey: false, shiftKey: false, metaKey: false, target, ...keys, preventDefault() { t = true; }}); return t; };
assert.ok(taken({altKey: true, key: 'ArrowLeft'})); assert.ok(!taken({key: 'ArrowLeft'}));
assert.ok(!taken({altKey: true, shiftKey: true, key: 'ArrowLeft'})); assert.ok(!taken({altKey: true, key: 'ArrowLeft'}, box));
a.apply({focus: 6, nodes: [node(9, 'TreeItem', 'src', [], {focusable: true})]});
assert.equal(item.attrs['aria-keyshortcuts'], undefined); assert.ok(!taken({altKey: true, key: 'ArrowLeft'}));
// A text field: the textarea that input methods type into keeps the page's focus and speaks
// for the field; a password field takes the focus itself, unless the <input> for phones' keyboards has it.
const field = (value) => node(9, 'TextInput', 'Name', [], {value, placeholder: 'Your name', focusable: true});
document.input = new El(); document.input.id = 'plum-text-input';
document.input.focus();
a.apply({focus: 9, nodes: [field('Ada')]});
assert.equal(document.activeElement, document.input);
assert.equal(document.input.attrs['aria-label'], 'Name');
assert.equal(document.input.attrs['aria-placeholder'], 'Your name');
assert.equal(document.input.attrs['aria-describedby'], item.id); assert.equal(item.textContent, 'Ada');
document.input.blur();
a.apply({focus: 8, nodes: []});
assert.equal(document.activeElement, group.children[0]);
a.apply({focus: 9, nodes: [node(9, 'PasswordInput', 'Password', [], {focusable: true})]});
assert.equal(document.activeElement, item); assert.deepEqual(a.actions, []);
document.input.id = 'plum-password-input'; document.input.focus(); a.actions = [];
a.apply({focus: 9, nodes: [node(9, 'PasswordInput', 'PIN', [], {focusable: true})]});
assert.equal(document.activeElement, document.input); assert.equal(document.input.attrs['aria-label'], 'PIN');
document.input.blur(); document.input.id = 'plum-text-input'; a.actions = [];
a.apply({focus: 9, nodes: [node(9, 'PasswordInput', 'Password', [], {focusable: true})]});
// Lists and tables: roles, places in a set, row and column numbers, sorting.
const attrs = (id) => a.nodes.get(id).attrs;
a.apply({focus: 0, nodes: [node(0, 'Window', '', [5, 20, 30]),
  node(20, 'List', 'Files', [21], {setSize: 500}), node(21, 'ListItem', 'a.txt', [], {setPosition: 42, setSize: 500}),
  node(30, 'Table', 'People', [31, 33], {rowCount: 1000, columnCount: 3}),
  node(31, 'Row', '', [32], {rowIndex: 1}), node(32, 'ColumnHeader', 'Name', [], {columnIndex: 1, sort: 'descending'}),
  node(33, 'Row', '', [34, 35], {rowIndex: 7}), node(34, 'Cell', 'Ada', [], {rowIndex: 7, columnIndex: 1}),
  node(35, 'GridCell', '36', [], {columnIndex: 2})]});
assert.equal(attrs(20).role, 'list'); assert.equal(attrs(20)['aria-setsize'], undefined);
assert.equal(attrs(21).role, 'listitem'); assert.equal(attrs(21)['aria-posinset'], '42'); assert.equal(attrs(21)['aria-setsize'], '500');
assert.equal(attrs(30).role, 'table'); assert.equal(attrs(30)['aria-rowcount'], '1000'); assert.equal(attrs(30)['aria-colcount'], '3');
assert.equal(attrs(31).role, 'row'); assert.equal(attrs(31)['aria-rowindex'], '1');
assert.equal(attrs(32).role, 'columnheader'); assert.equal(attrs(32)['aria-sort'], 'descending');
assert.equal(attrs(34).role, 'cell'); assert.equal(attrs(34)['aria-colindex'], '1'); assert.equal(attrs(35).role, 'gridcell');
// A color picker: a group with its parts, whose sliders say more than a number.
a.apply({focus: 0, nodes: [node(0, 'Window', '', [36]), node(36, 'ColorWell', '', [37], {value: '#336699'}),
  node(37, 'Slider', 'Saturation and brightness', [], {number: 67, minimum: 0, maximum: 100, value: '67 %, 60 %', focusable: true})]});
assert.equal(attrs(36).role, 'group'); assert.equal(attrs(36)['aria-label'], '#336699');
assert.equal(attrs(37).role, 'slider'); assert.equal(attrs(37)['aria-valuenow'], '67');
assert.equal(attrs(37)['aria-valuetext'], '67 %, 60 %');
// A live region stays one while it is written: aria-live is never taken away and put back,
// and the same text is not written again.
a.apply({focus: 0, nodes: [node(0, 'Window', '', [5, 40]), node(40, 'Label', 'Ready', [], {live: 'polite'})]});
const status = a.nodes.get(40);
assert.equal(status.attrs['aria-live'], 'polite');
let writes = 0; let text = status.textContent;
Object.defineProperty(status, 'textContent', {get: () => text, set: (t) => { ++writes; text = t; }});
status.removeAttribute = function(k) { assert.notEqual(k, 'aria-live'); delete this.attrs[k]; };
a.apply({focus: 0, nodes: [node(40, 'Label', 'Ready', [], {live: 'polite', description: 'moved'})]});
assert.equal(writes, 0);
a.apply({focus: 0, nodes: [node(40, 'Label', 'Saved', [], {live: 'polite'})]});
assert.equal(writes, 1); assert.equal(text, 'Saved');
delete status.removeAttribute;
a.apply({focus: 0, nodes: [node(40, 'Label', 'Saved')]});
assert.ok(!('aria-live' in status.attrs));
// Nested removal forgets subtrees.
a.apply({focus: 0, nodes: [node(0, 'Window', '', [])]});
assert.equal(a.nodes.size, 1); assert.equal(document.activeElement, null);
console.log('ok');
