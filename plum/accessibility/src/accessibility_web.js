// SPDX-License-Identifier: MPL-2.0
// Screen readers in the browser: a hidden copy of the accessibility tree in the page
// (Emscripten JS library, linked with --js-library by plum_accessibility).
//
// Each node is a transparent element with an ARIA role, name and state, placed over the
// canvas where the node is drawn (position: fixed, viewport = window coordinates, since the
// canvas fills the window), so screen readers find things where they are and touch
// exploration works. The elements take no pointer events: the mouse still reaches the
// canvas. Keys reach the engine as before (GLFW listens on the window), also while an
// element has focus. A screen reader's activation (a click event on an element) and its
// focus moves become action requests the engine polls (plum_a11y_take).
//
// While a text field has focus, the page's focus is in the <textarea> input methods type
// into, or the <input> for passwords (plum/platform/src/text_input_web.cpp): it then speaks for
// the field's element.

addToLibrary({
  $engineA11y: {
    nodes: null,        // id -> element (a Map, made on first use: library objects are
                        // serialized at build time)
    root: null,         // the window node's element
    focus: 0,           // the node the engine reported as focused
    focusing: false,    // true while the engine moves focus (focus events are its own)
    actions: [],        // "c <id>" / "f <id>" lines for plum_a11y_take
    roles: {
      Dialog: 'dialog',
      Group: 'group',
      Image: 'img',
      Button: 'button',
      CheckBox: 'checkbox',
      Switch: 'switch',
      RadioGroup: 'radiogroup',
      RadioButton: 'radio',
      Slider: 'slider',
      SpinButton: 'spinbutton',
      ProgressIndicator: 'progressbar',
      ComboBox: 'combobox',
      ListBox: 'listbox',
      ListBoxOption: 'option',
      Menu: 'menu',
      MenuBar: 'menubar',
      MenuItem: 'menuitem',
      MenuItemCheckBox: 'menuitemcheckbox',
      TabList: 'tablist',
      Tab: 'tab',
      TabPanel: 'tabpanel',
      TextInput: 'textbox',
      MultilineTextInput: 'textbox',
      PasswordInput: 'textbox',
      ScrollView: 'group',
      ColorWell: 'group',
      Tooltip: 'tooltip',
      Tree: 'tree',
      TreeItem: 'treeitem',
      Splitter: 'separator',
      List: 'list',
      ListItem: 'listitem',
      Table: 'table',
      Grid: 'grid',
      Row: 'row',
      Cell: 'cell',
      GridCell: 'gridcell',
      ColumnHeader: 'columnheader',
      Link: 'link',
      Heading: 'heading',
    },
    // Attributes written from a node; cleared before each write, so removed state goes too.
    attributes: ['role', 'aria-label', 'aria-description', 'aria-placeholder', 'aria-checked', 'aria-expanded', 'aria-selected', 'aria-valuenow', 'aria-valuemin', 'aria-valuemax', 'aria-valuetext', 'aria-disabled', 'aria-readonly', 'aria-modal', 'aria-multiline', 'aria-level', 'aria-orientation', 'aria-posinset', 'aria-setsize', 'aria-rowcount', 'aria-colcount', 'aria-rowindex', 'aria-colindex', 'aria-sort', 'aria-multiselectable', 'aria-keyshortcuts', 'tabindex'],

    element: function(id) {
      let el = this.nodes.get(id);
      if (!el) {
        el = document.createElement('div');
        el.dataset.engineNode = String(id);
        el.id = 'plum-a11y-' + id;
        el.style.cssText = 'position:fixed;margin:0;padding:0;border:0;overflow:hidden;' +
                           'opacity:0;pointer-events:none;white-space:pre;font-size:1px;';
        // A screen reader's "press" arrives as a click; its focus moves as focus events.
        el.addEventListener('click', (event) => {
          event.preventDefault();
          this.actions.push('c ' + id);
        });
        el.addEventListener('focus', () => {
          if (!this.focusing && this.focus !== id) {
            this.actions.push('f ' + id);
          }
        });
        // Keys the engine uses while this node has the focus: not also the browser's
        // (Alt+ArrowLeft goes back in its history). They still reach the engine.
        el.addEventListener('keydown', (event) => {
          if (this.takesKey(el, event)) event.preventDefault();
        });
        this.nodes.set(id, el);
      }
      return el;
    },

    // Whether a key pressed on `el` itself is one of its aria-keyshortcuts ("Alt+ArrowUp ...").
    takesKey: function(el, event) {
      if (event.target !== el) return false;
      const pressed = [event.ctrlKey && 'Control', event.altKey && 'Alt', event.shiftKey && 'Shift',
                       event.metaKey && 'Meta', event.key].filter(Boolean).join('+');
      return (el.getAttribute('aria-keyshortcuts') || '').split(' ').includes(pressed);
    },

    // Only when it differs: writing the same text again would be spoken again in a live region.
    setText: function(el, text) {
      if (el.textContent !== text) el.textContent = text;
    },

    write: function(el, node) {
      // Not among the attributes cleared below: a region has to be live before its text changes.
      const live = node.live || null;
      if (el.getAttribute('aria-live') !== live) {
        if (live)
          el.setAttribute('aria-live', live);
        else
          el.removeAttribute('aria-live');
      }
      for (const name of this.attributes) {
        el.removeAttribute(name);
      }
      const role = this.roles[node.role];
      if (role) {
        el.setAttribute('role', role);
      }
      const set = (name, value) => el.setAttribute(name, String(value));
      if (node.role === 'Label') {
        this.setText(el, node.name);  // plain text: read as is
      } else if (node.role === 'TextInput' || node.role === 'MultilineTextInput') {
        this.setText(el, node.value);  // a textbox's value is its content
        if (node.name) set('aria-label', node.name);
      } else {
        if (node.children.length === 0) this.setText(el, '');
        const label = node.name || (node.role === 'ComboBox' || node.role === 'ColorWell' ? node.value : '');
        if (label) set('aria-label', label);
        if (node.value && (node.role === 'ComboBox' ? node.name : node.role === 'Slider')) {
          set('aria-valuetext', node.value);
        }
      }
      if (node.description) set('aria-description', node.description);
      if (node.placeholder) set('aria-placeholder', node.placeholder);
      if (node.role === 'MultilineTextInput') set('aria-multiline', 'true');
      if ('checked' in node) set('aria-checked', node.checked);
      if ('expanded' in node) set('aria-expanded', node.expanded);
      if ('selected' in node) set('aria-selected', node.selected);
      if ('level' in node) set('aria-level', node.level);
      if ('setPosition' in node) {  // ARIA has the size on the items, not on what holds them
        set('aria-posinset', node.setPosition);
        if ('setSize' in node) set('aria-setsize', node.setSize);
      }
      if ('rowCount' in node) set('aria-rowcount', node.rowCount);
      if ('columnCount' in node) set('aria-colcount', node.columnCount);
      if ('rowIndex' in node) set('aria-rowindex', node.rowIndex);
      if ('columnIndex' in node) set('aria-colindex', node.columnIndex);
      if ('sort' in node) set('aria-sort', node.sort);
      if ('vertical' in node) set('aria-orientation', node.vertical ? 'vertical' : 'horizontal');
      if ('number' in node) {
        const percent = node.role === 'ProgressIndicator';
        set('aria-valuenow', percent ? Math.round(node.number * 100) : node.number);
        if ('minimum' in node) set('aria-valuemin', percent ? 0 : node.minimum);
        if ('maximum' in node) set('aria-valuemax', percent ? 100 : node.maximum);
      }
      if (node.keyShortcuts) set('aria-keyshortcuts', node.keyShortcuts);
      if (node.disabled) set('aria-disabled', 'true');
      if (node.readOnly) set('aria-readonly', 'true');
      if (node.modal) set('aria-modal', 'true');
      if (node.multiselectable) set('aria-multiselectable', 'true');
      // Focusable by screen readers and the engine, never by Tab (the engine has its own order).
      if (node.focusable) set('tabindex', '-1');
      const [x0, y0, x1, y1] = node.bounds;
      el.style.left = x0 + 'px';
      el.style.top = y0 + 'px';
      el.style.width = Math.max(x1 - x0, 0) + 'px';
      el.style.height = Math.max(y1 - y0, 0) + 'px';
    },

    // Puts `el`'s child elements in the order of `ids`; children no longer listed are gone
    // (with their subtrees).
    arrange: function(el, ids) {
      const wanted = ids.map((id) => this.element(id));
      const keep = new Set(wanted);
      for (const child of Array.from(el.children)) {
        if (!keep.has(child)) {
          this.forget(child);
          child.remove();
        }
      }
      wanted.forEach((child, i) => {
        if (el.children[i] !== child) {
          el.insertBefore(child, el.children[i] || null);
        }
      });
    },

    forget: function(el) {
      this.nodes.delete(Number(el.dataset.engineNode));
      for (const child of Array.from(el.children)) {
        this.forget(child);
      }
    },

    // The element of the platform's text input, if it has the page's focus.
    textInput: function() {
      const active = document.activeElement;
      return active && ['plum-text-input', 'plum-password-input'].includes(active.id) ? active : null;
    },

    // Gives it the name of the focused field `el`; the field's text is its description (the
    // textarea itself stays empty).
    describeTextInput: function(input, el) {
      for (const name of ['aria-label', 'aria-placeholder', 'aria-multiline']) {
        if (el.hasAttribute(name)) {
          input.setAttribute(name, el.getAttribute(name));
        } else {
          input.removeAttribute(name);
        }
      }
      input.setAttribute('aria-describedby', el.id);
    },

    apply: function(update) {
      if (!this.nodes) {
        this.nodes = new Map();
      }
      if (!this.root) {
        this.root = this.element(0);
        // Its elements show outside it: while the canvas is moved up for a keyboard, so is this.
        this.root.style.cssText += 'left:0;top:0;width:0;height:0;overflow:visible;';
        document.body.appendChild(this.root);
      }
      for (const node of update.nodes) {
        const el = this.element(node.id);
        if (node.id === 0) {
          el.setAttribute('role', 'group');
          el.setAttribute('aria-label', node.name || document.title);
        } else {
          this.write(el, node);
        }
        this.arrange(el, node.children);
      }
      if (update.focus !== this.focus) {
        this.focus = update.focus;
        const el = this.nodes.get(update.focus);
        this.focusing = true;
        if (el && this.textInput() && el.getAttribute('role') === 'textbox') {
          // Focus is there already.
        } else if (el && update.focus !== 0 && el.hasAttribute('tabindex')) {
          el.focus({ preventScroll: true });
        } else if (document.activeElement && this.root.contains(document.activeElement)) {
          document.activeElement.blur();
        }
        this.focusing = false;
      }
      const input = this.textInput();
      const field = this.nodes.get(this.focus);
      if (input && field && this.focus !== 0) {
        this.describeTextInput(input, field);
      }
    },
  },

  plum_a11y_update__deps: ['$engineA11y', '$UTF8ToString'],
  plum_a11y_update: (json) => {
    engineA11y.apply(JSON.parse(UTF8ToString(json)));
  },

  plum_a11y_take__deps: ['$engineA11y', '$stringToNewUTF8'],
  plum_a11y_take: () => {
    if (engineA11y.actions.length === 0) {
      return 0;
    }
    const text = engineA11y.actions.join('\n');
    engineA11y.actions = [];
    return stringToNewUTF8(text);  // freed by the caller
  },
});
