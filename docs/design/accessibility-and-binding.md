# Design note: accessibility tree and state binding

Status (2026-12-17): Part 2 (state binding) is implemented, keyed lists included (see
docs/NOTES.md, "States and bindings" and "Keyed lists"; the user guide, "State and bindings"). Part 1: the
tree, actions and the macOS adapter are implemented (docs/NOTES.md, "Accessibility"; the guide,
"Accessibility"); the web keeps a hidden copy of the tree in the page, always on (owner,
2026-12-17); Windows/Linux adapters and text runs are open. Differences from
this proposal: widgets do not write `Accessible` themselves; the tree builder describes them
from their components, and `Accessible` only adds or overrides.

Both features change how widgets are written, which is why they come before the other
desktop/game items. They are independent of each other; they share one idea: a widget
*describes* itself (what it is, what it shows) and the engine keeps the outside world
(screen readers, app state) in sync with that description, instead of every app doing it
by hand.

---

## Part 1: accessibility tree

### Goal

Screen readers (VoiceOver, Narrator/NVDA/JAWS, Orca) and other assistive technology can
read and operate every engine widget on macOS, Windows and Linux. Games pay nothing while no
assistive technology is connected.

### Platform layer: AccessKit

Writing three platform bridges (UI Automation over COM, NSAccessibility in Objective-C,
AT-SPI over D-Bus) is several months of platform work. AccessKit does exactly this and is what
Slint, egui and Bevy use. Its C binding, `accesskit-c` (0.24.0, 2026-12-06), has adapters for
Unix (AT-SPI), Windows and macOS (each "direct" and "subclassing"), plus iOS and Android.

- **Decision (owner, 2026-12-17): AccessKit is the platform layer.**
- **Build:** CMake package (`find_package(ACCESSKIT)`, target `accesskit`); the engine's
  CMake build sees only that package, no Rust. It is **not in nixpkgs**. Two ways to provide
  it (question 1):
  1. *Pinned prebuilt release archives* (`fetchurl` + hash per platform). No Rust anywhere;
     this is what Godot does (`accesskit_sdk_path`). An exception to the flake's
     "everything from pinned sources" rule.
  2. *Built from source* in `nix/accesskit-c.nix` (`rustPlatform` + a cargo vendor hash, Rust
     1.87+), like `nix/fruit.nix`. Keeps the rule; a Rust toolchain inside the package build
     only (developers never run cargo), a longer first build and a bigger nix store.
- **Platforms:** adapters for macOS, Windows and Linux (x86 and ARM; Rust targets all of
  them); also iOS and Android. None for the web: the web build links no AccessKit and uses
  the no-op implementation.
- **Adapters for GLFW windows:** the *subclassing* adapters hook an existing window, which
  fits GLFW: macOS `accesskit_macos_subclassing_adapter_for_window(NSWindow*, ...)`, Windows
  `accesskit_windows_subclassing_adapter_new(HWND, ...)`, Unix
  `accesskit_unix_adapter_new(...)` (no window handle; we report window bounds and focus
  with `..._set_root_window_bounds` / `..._update_window_focus_state`). The upstream examples
  use SDL and raw Win32, not GLFW, so a prototype on macOS comes first (risk: GLFW's
  content view and the subclassing must cooperate).
- **Lazy:** adapters take an *activation* callback that returns the first full tree. Before
  an assistive technology asks, we build nothing; afterwards, `..._update_if_active(adapter,
  factory, userdata)` calls our factory only while active.
- **Web:** AccessKit has no web adapter. A browser needs a hidden DOM mirror (transparent,
  absolutely placed elements with ARIA roles, as Flutter does). Proposed as a later phase
  (question 2).

Alternatives considered (web search 2026-12-17; no C/C++ library does what AccessKit does):

- Own bridges for UI Automation (COM), NSAccessibility (Objective-C++) and AT-SPI (D-Bus):
  what Qt, Flutter and JUCE do; months of work, three object models, each tested with real
  screen readers. Possible later behind `IAccessibility` if full control is ever needed.
- Igalia Acacia (C++): reads other applications' trees (testing), AT-SPI only so far.
- xa11y (Rust): also a client for testing and automation.
- Tolk, SpeechCore, Prism: make a screen reader *speak* a string; useful for game
  announcements, but they do not let a screen reader browse or operate widgets.
- Godot 4.5 added (partial) screen reader support through accesskit-c, linked from the
  prebuilt C libraries.

Not confirmed from the documentation and to check in the prototype: the coordinate units of
`accesskit_rect` (logical vs physical pixels; AccessKit has a per-node transform, so a root
transform with the content scale is the likely answer), whether updates may contain only
changed nodes (AccessKit's model is "push changed nodes; others are kept", to verify), and on
which thread action callbacks run.

### Engine side: three pieces

Kept to the project's interface/impl split: everything except the adapter is engine code
without AccessKit, testable with the mock renderer.

1. **`Accessible` component** (`ecs/accessibility.hpp`): what an entity is for a screen reader.

   ```cpp
   struct Accessible {
     AccessRole role{AccessRole::None};   // engine-owned enum, mapped to AccessKit roles
     std::string name{};                  // "Sound", "Save"; empty: from the label child
     std::string description{};           // longer help; Tooltip text by default
     std::string value{};                 // "50 %", the field's text
     std::optional<bool> checked{};       // checkbox, switch, radio, checked menu item
     std::optional<bool> expanded{};      // dropdown, submenu row
     std::optional<AccessRange> range{};  // slider, number field, progress bar: min/max/value/step
     bool disabled{false};
     std::string liveRegion{};            // "polite"/"assertive" for status lines
   };
   ```

   - **Widgets fill it themselves** in their update step, from their own component, so an app
     using `Checkbox` gets `role = CheckBox, name = label, checked = checked` for free. A
     separate `AccessibleOverride` (or setting fields that the widget leaves alone; to decide
     in the implementation) lets apps rename or describe things ("Close settings" for a ×
     button).
   - Proposed role mapping: `makeWindow` -> Window (title = name), `Modal` -> Dialog (modal
     flag), Button, CheckBox, Switch, RadioGroup + RadioButton, Slider, SpinButton (number
     field), ProgressIndicator, ComboBox + ListBox/ListBoxOption (dropdown and its popup),
     Menu + MenuItem/MenuItemCheckBox, TabList + Tab + TabPanel, TextInput /
     MultilineTextInput / PasswordInput, Label (plain `TextVisual`), ScrollView, ColorWell,
     Tooltip. Plain boxes and layout rows have no role and are flattened away.

2. **Tree builder** (`detail::AccessibilityTree`, pure): one walk from the root with the same
   rules as drawing and picking: `Hidden` subtrees and fully clipped entities are left out;
   entities without a role are skipped and their children attach to the nearest ancestor
   with one; stacking order (nested contexts) gives the child order; popups (dropdown list,
   context menu) are attached to their owner widget rather than to the scene's top entity, so
   a screen reader finds the list under the combo box. Results:
   - **Node ids = flecs entity ids** (64-bit, generation included, so a recycled id is a
     different node; AccessKit node ids are 64-bit too).
   - **Bounds** from `WorldTransform2D` and `LayoutRect` (rotated entities: their bounding
     box).
   - **Focus** from `FocusManager::focused()`.
   - **Changed nodes only:** a hash of each node's last sent description (the same idea as
     `LayoutInputs`), so a quiet frame sends nothing and a toggled checkbox sends one node.
   - Cost when no assistive technology is active: zero (the builder does not run).

3. **Actions back into the engine:** AccessKit action requests are copied into a queue
   (thread-safe, in case they arrive on another thread) and turned into ordinary engine
   input at the start of `UiSystem::update`, so widgets need no new code paths:

   | AccessKit action | Engine |
   |---|---|
   | Click (default action) | `bubble(entity, Click{})`, as keyboard activation does |
   | Focus | `requestFocus(world, entity)` |
   | Increment / Decrement | the Up/Down `KeyInput` the slider and number field already take |
   | SetValue | text fields: replace text (emits `TextChanged`); sliders: set `value` |
   | Expand / Collapse | dropdown `open`, submenu path |
   | ScrollIntoView | the scroll-into-view used on focus changes |
   | ShowContextMenu | `ContextRequested` at the entity, as Shift+F10 does |

   A modal blocks these actions outside it, like pointer input (`blockedByModal`).

### Not in the first version

- Text navigation by character/word inside text fields (AccessKit's text-run nodes with
  character positions): the first version gives the value and selection only. Screen readers
  read the field, but character-wise review needs the runs (phase 2; our shaped runs already
  have the carets it needs).
- The web DOM mirror (question 2).
- High-contrast and reduced-motion system settings (small, separate items: theme and
  animation clock).

### Platform layer API

```cpp
// platform/accessibility.hpp (api target; no AccessKit types)
class IAccessibility {
 public:
  virtual bool active() const = 0;                       // an assistive technology is connected
  virtual void update(const AccessTreeUpdate& changes) = 0;
  virtual std::vector<AccessActionRequest> takeActions() = 0;
};
```

Bound by the window's Fruit component (it needs the native handle); a no-op implementation
on the web and when AccessKit is not built. `UiSystem` takes it as an optional pointer.

### Testing and the sandbox

- Unit tests on the builder: roles/names for every widget, flattening, hidden/clipped
  entities, popups under their owner, modal flag, only changed nodes sent, actions mapped to
  clicks/focus/keys and blocked by modals.
- Adapter: by hand with VoiceOver first (owner), later Narrator and Orca. CI can only build it.
- Sandbox: an "Accessibility" Gallery page showing the tree as text (role, name, value per
  node, focused node marked) so the tree can be checked without a screen reader, and
  `report(...)` lines for actions arriving from a screen reader.

---

## Part 2: state binding

### Problem today

The sandbox's Settings window (`sandbox/settings.cpp`) shows it: "Sound" lives in the
checkbox component, in a context menu, and in a reset dialog. Each place writes the others by
hand (`sound.ensure<Checkbox>().checked = ...`), the menu cannot show whether sound is on, and
a fourth place would need edits in all three. Labels that show a value (`"%d copies"`) need
an observer per source. Desktop apps are mostly this kind of code.

### Proposal: state cells and bindings

A small reactive layer, in the style of Slint properties, Qt's `QProperty` and SolidJS
signals, built on the existing widgets (no widget is replaced and no event is removed):

```cpp
State<bool> sound{true};
State<int> detail{1};

// Two-way: the checkbox shows `sound`, and clicking it writes `sound`.
bind(child(window).set<Checkbox>({.label = "Sound"}), &Checkbox::checked, sound);
bind(child(window).set<RadioGroup>({.options = {"Low", "Mid", "High"}}), &RadioGroup::selected, detail);

// One-way, computed: re-run when a State it read changes.
bindText(label, [=] { return std::format("Detail: {}", names[detail.get()]); });
bindShown(advancedPanel, [=] { return detail.get() == 2; });
bindWith<ContextMenu>(window, [=](ContextMenu& menu) {   // any component, any field
  menu.items[0].submenu[0].checked = sound.get();        // (needs MenuItem::checked, new)
});

// Reset is now one place, and every view follows.
sound.set(true); detail.set(1);
```

- **`State<T>`:** a shared cell (copyable handle to a value + a version counter). `get()`
  reads and, inside a binding, records the dependency; `set(v)` stores and bumps the version
  only when the value changed (`T` must be equality-comparable). Plain C++, no flecs: app
  models can own states without knowing the UI.
- **Computed bindings** (`bindText`, `bindShown`, `bindWith<C>`, and generic `effect`)
  record which states they read on each run and re-run only when one of those versions
  changed. Dependencies are re-collected every run, so conditional reads work.
- **Two-way bindings** (`bind(entity, &C::field, state)`) remember the last value they
  wrote. Each pass: if the component's field differs from it, the user changed the widget,
  so the state is written; otherwise, if the state changed, the field is written. When both
  changed in the same frame, the state wins (question 3).
- **Lifetime:** bindings are a component on the bound entity (`Bindings`, a small vector),
  destroyed with it. No dangling callbacks, no manual unsubscription.
- **When they run:** a `updateBindings(world)` pass in `UiSystem::update`, before layout,
  and again after the event phase when a handler set a state (the same trigger as the
  existing "layout after events"), so a click that changes a state shows in the same frame.
  Writes go through `set`/`modified`, so the widgets' `OnSet` observers and layout change
  detection see them.
- **On-demand frames:** `State::set` bumps a global change counter; `UiSystem::nextFrameIn`
  asks for a frame when it moved, so code that sets a state between frames (a network
  reply, a timer) redraws without calling `requestFrame` by hand.
- **Cost:** one version comparison per dependency per frame for quiet bindings; a few
  thousand bindings stay far below the layout cost. Single-threaded, like the rest of the
  ECS.

### Threads

The engine is single-threaded: the flecs world, layout, widgets and the binding pass run on
the main thread. A `State::set` from a worker thread would race with bindings reading it, and
dependency tracking (which records reads per running binding) would break. Rule: **states
belong to the UI thread; other threads post to it** (as Qt's queued connections, Slint's
`invoke_from_event_loop` and SwiftUI's main actor do).

- `UiPoster` (implemented as a handle instead of `postToUi(world, fn)`, so worker threads
  never touch the flecs world): `uiPoster(world)` on the UI thread, `poster.post(fn)` from
  any thread; run at the start of the next `UiSystem::update`.
- `IWindow::wake()` (`glfwPostEmptyEvent`, which GLFW allows from any thread): posting wakes
  a loop sleeping in `waitEvents` with on-demand frames.
- Debug builds: a `State` records the thread that created it and asserts on `get`/`set` from
  another thread, so misuse shows at once instead of as a rare race.
- Not proposed: atomic states. They make one value safe, not consistent: a worker setting two
  related states could let a binding see one new and one old value.
- The same queue carries AccessKit action requests (they may arrive on another thread). Games
  that run flecs systems on worker threads follow the same rule.
- The web build stays single-threaded (threads there need SharedArrayBuffer and COOP/COEP
  headers).

### Lists (phase 2)

`bindEach(container, State<std::vector<T>>, key, makeRow)`: keyed reconciliation (rows
created, deleted and reordered by key, kept rows untouched), which is also the foundation for
virtualized lists (roadmap 3.3: only rows in view become entities). Implemented 2026-12-17
(rows get their item as a `State<T>`, and may write it back).

### What it is not

- No markup language. A declarative file format (like `.slint` or XAML) could later compile
  to entities + bindings; bindings are its prerequisite, not the other way round.
- No replacement for events. `Toggled`, `Click` etc. stay; bindings are an optional layer
  that apps adopt where it helps. The guide gets a section and the Settings window is
  rewritten with it as the demo (state shared by checkbox, menu and reset dialog).

---

## Suggested order

1. Bindings (smaller, no new dependency, immediately useful; the Settings window is the test
   case). About one to two working sessions incl. guide, sandbox and tests.
2. `Accessible` component, widget descriptions and the tree builder with the debug view
   (engine only, fully testable).
3. AccessKit package in nix and the macOS adapter; check with VoiceOver (owner).
4. Windows and Linux adapters as those platforms get builds (roadmap 2.6).

## Decisions (owner, 2026-12-17)

1. AccessKit, **built from source** in a nix recipe like the other dependencies.
2. Web accessibility (DOM mirror): **later**.
3. Two-way bindings: when code and the user change a value in the same frame, **code wins**.
4. Names: `State<T>`, `bind`, `bindText`, `effect` (and `bindShown`, `bindWith`).
5. Order: **bindings first**, then accessibility.
