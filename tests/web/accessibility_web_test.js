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
// A text field: the textarea that input methods type into keeps the page's focus and speaks
// for the field; a password field (no textarea) takes the focus itself.
const field = (value) => node(9, 'TextInput', 'Name', [], {value, placeholder: 'Your name', focusable: true});
document.input = new El();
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
// Nested removal forgets subtrees.
a.apply({focus: 0, nodes: [node(0, 'Window', '', [])]});
assert.equal(a.nodes.size, 1); assert.equal(document.activeElement, null);
console.log('ok');
