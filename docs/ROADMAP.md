# PLUM roadmap

Open points only (owner, 2026-12-17): when an item is finished, delete it here and describe what was built in `docs/NOTES.md`. Linked from `HANDOFF.md`; quoted section names ("Rendering", ...) are sections of `docs/NOTES.md`; history in git. Item numbers stay as they are: the notes and design documents refer to them.

Priorities (owner, 2026-12-23: PLUM is to be portable, for desktop and games; desktop comes first). Every point has one tag; `grep P1 docs/ROADMAP.md` gives the work list:

- `P1`: next. Bugs, protecting the architecture, what desktop programs need.
- `P2`: after that. Other platforms, games, larger gaps. "Needs hardware": waits for a machine, not for code.
- `P3`: when someone needs it.

The owner tries new features by hand in the desktop sandbox on the Mac as they are added (2026-12-23), so that is not tracked here. Hand checks listed below are those the sandbox on the Mac does not cover.

1. **Weaknesses and risks** (project analyses 2026-12-16 and 2026-12-22, added by the owner; the other points of the first are done):
   1. *Scene pass:*
      - `P3` It is plain recursion.
   2. *Coverage gaps:*
      - `P2` The rounded-corner and shadow GPU tests ran on Metal and software Vulkan only (needs hardware).
      - `P2` No real browser/mobile GPU test (see 2.7).
      - `P2` No Wayland build; the Windows build never ran on a real PC (see 2.7).
   3. *Bugs* (2026-12-22, each reproduced; fix each with a test):
      - `P1` Cloning can change texts: `Cloner::remap` (`ecs/src/clone.cpp`) redirects references by replacing entity paths in each component's JSON, so any string equal to the full path of a copied entity is replaced too (a top-level entity named `Save` with a label "Save": the copy's label reads `#681`). Redirecting entity fields directly, as 2.3 (a) plans for speed, fixes both.
      - `P1` A failed settings write is not retried: `SettingsStore::flush` marks the store clean before saving and `ISettingsBackend::save` reports no result, so the changes wait until some setting changes again.
      - `P1` An unreadable settings file is overwritten: `FileBackend::load` treats a read error as "no settings", and the next save replaces the file. A missing file and a failed read must differ.
   4. *Splitting `plum/ecs`* (owner, 2026-12-22): about half of the engine's code is one CMake target, and nothing stops the core (scene, layout, input, focus, scrolling, text fields, themes, animation, bindings) from using what is built on it. It is still nearly clean, so in this order:
      1. `P1` A test that fails when core files include widgets, templates, persistence or native windows; before it, remove the two such includes there are (`bindings.cpp` -> `widgets.hpp`, `scroll.cpp` -> `native_window.hpp`).
      2. `P1` Every area describes its own components: `reflection.cpp` knows those of all areas, so templates and undo depend on every widget; `registerReflection` should only call the areas. Likewise the restoring of tabs and torn-off tab windows moves from `persistence.cpp` to the tabs.
      3. `P2` Separate targets, e.g. `plum_ui_core`, `plum_widgets`, `plum_templates` (names and cut open), so that a program can leave out templates or widgets. `UiSystem` names every feature in its constructor and in `update`: it needs optional steps, as the dev tools have, with their order still explicit (no general plugin system). Best done with embedding in games (3.2), which shows the cut that is needed.
2. **Open points** (collected 2026-12-13 at the owner's request):
   1. *Widgets:*
      - `P2` Tree view: multi-selection (Ctrl/Shift).
      - `P2` Tree view: moving an item by keyboard (and an accessible equivalent of the drag).
      - `P2` Tree view: expand and collapse as screen-reader actions (AccessKit has `Expand`/`Collapse`; now only Click).
      - `P2` Tree view: screen readers in a virtualized tree (only the rows that exist are reported; AccessKit has set size and position in set).
      - `P3` Tree view: persisting expanded items and selection (`Persist`).
      - `P3` Tree view: item icons.
      - `P3` Keys pressed in the frame a context menu opens go to the old focus (the popup takes focus a frame later).
      - `P3` The switch track color fades with the knob.
      - `P3` Browser-test steps for the Gallery, submenus and tab dragging.
      - `P3` Snapping: eased snapping and snap areas (the owner chose instant snapping and circular radii for now, 2026-12-18).
      - `P3` Snapping: moving a snapped item between points by keyboard.
      - `P3` Snapping: accessibility (announcing a capture, exposing connections such as "plug connected to C.in"; drags have no accessible equivalent yet).
      - `P3` Snapping: a browser-test step for the Gallery's Snapping page (sockets and wire ends log no anchors: they have no `LayoutRect`).
      - `P3` Snapping: sockets sticking out at the canvas edge (`confine` keeps the box inside, not its sockets: half-clipped sockets and wire ends; options: inset sockets, a margin for `confine`, confining by the subtree's extent).
      - `P3` Snapping: a warning or support for laid-out snapped items (the follow pass skips items a `LayoutContainer` places; now they must be `Floating`).
      - `P3` Snapping across native windows (the search covers the drag's own window only).
      - `P3` Snapping: lifting items snapped to a dragged subtree mid-drag from code (`CarriedByDrag` is computed at drag start).
      - `P3` `effectiveDrawOrder()` including the drag lift (only the draw pass applies it, also for plain drags).
      - `P3` A `SnapFollowed` event if app logic needs to react to being carried along (left out on purpose, 2026-12-18: `Snapped`/`Unsnapped` cover the logic, `PathThrough` the drawing).
   2. *Animation:*
      - `P3` Animating laid-out entities (layout overwrites positions and sizes it places; e.g. a layout transition that eases children to their new places).
      - `P3` Keyframe sequences of more than two values.
   3. *Performance.* (a) to (d) are about making and changing instances of templates (collected 2026-12-22, owner; a profile of `instantiate` with `bench/template_bench`, about 0.2 ms for a card of 12 entities; compare its instruction counts, not times), in the suggested order:
      - `P1` (a) `Cloner::remap` (`ecs/src/clone.cpp`; with its bug in 1.3) turns every described component of every copy into JSON and searches it for every copied entity's path, though few hold references: 48 % of `instantiate`, quadratic in the template's size, also in `cloneSubtree`; the template sync's reference handling (`targetsOf`, `setTargets` in `templates.cpp`) shows how to redirect entity fields directly, but references inside nested values (structs, lists of structs) must still be found.
      - `P2` (b) `isCopiedComponent` builds a component's path as text each time it is asked: 8 %; the answer could be kept per component (with (a): one file, covered by the clone and template tests).
      - `P3` (c) Components are set on a copy one by one, each moving the entity to another flecs table: about a third; adding them at once needs the observers to see them in the right order, so only if (a) and (b) are not enough.
      - `P2` (d) From reading, not measured: a template change checks every entity with `Behaviors` again (`checkAllBehaviors`), not only those of the changed templates; the Inspector's detail panel compares every field of an instance with its template in every frame.
      - `P3` Draw-call reduction only if measurements call for it (measured 2026-12-16: not needed; options in "Rendering": a shared box/image shader, overlap-aware reordering).
      - `P3` Per-rect view rects instead of scissors and damage for order-only changes (see "Rendering").
   4. *Text and input:*
      - `P2` Line breaking for Chinese and Japanese (UAX #14; now lines break at spaces, else between any characters).
      - `P2` Input methods: typing real Japanese, Pinyin and Korean, dead keys and the candidate list's place by hand, on the Mac and in Safari and Firefox.
      - `P2` Input methods: trying Windows on a PC (needs hardware).
      - `P2` Input methods: showing the composed text on X11 (XIM preedit callbacks; accepted text arrives).
      - `P2` Input methods: marking the clause being converted.
      - `P2` Input methods: a check with a screen reader on the web (the textarea speaks for the field).
      - `P3` Input methods: converting accepted text again (the system asking for the text around the caret).
      - `P3` Explicit bidi controls (RLE, LRI, ...) and a forced paragraph direction.
      - `P3` A caret affinity for soft-wrap boundaries.
      - `P3` Hit areas for text runs.
      - `P3` Kinetic (fling) scrolling for touch.
   5. *Paths:*
      - `P3` Hit tests on strokes and fills (a `PathVisual` does not take the pointer yet).
      - `P3` Layout measuring a `PathVisual` (now it needs a size given).
      - `P3` A self-intersecting translucent stroke blends twice where it crosses.
      - `P3` Antialiased edges for bent images (the strip uses the image's own edges).
      - `P3` A browser-test step for the Gallery's Paths page.
   6. *Rendering:*
      - `P2` Resolution-aware (@2x) images.
      - `P2` Nine-slice images.
      - `P2` sRGB-correct blending and filtering.
      - `P3` Rounded images (avatars).
      - `P3` Per-corner theme radius roles (the sandbox card's header takes `windowRadius` once, so it does not follow theme changes).
      - `P3` Exact Gaussian shadow corners (the distance-based blur is a little fuller outside corners).
   7. *Platforms and testing* (Windows: cross-compiled, tests in Wine; see "Platform and web"):
      - `P1` Windows: a UTF-8 manifest and an icon for programs, programs without a console window.
      - `P2` Windows: trying it on a real PC, Vulkan and OpenGL (needs hardware).
      - `P2` Windows: Direct3D shaders (need a Windows machine or `d3dcompiler_47.dll` in Wine for `shaderc`).
      - `P2` Windows: frames during moves and live resize.
      - `P2` Portable Linux programs (`linux-portable`): trying them on a PC with a GPU and a desktop (needs hardware).
      - `P2` Portable Linux programs: a `.desktop` file and an icon.
      - `P2` Kept frames and partial redraws on Vulkan/OpenGL/X11 (needs hardware).
      - `P2` Native Wayland (needs a `wl_egl_window` for bgfx).
      - `P2` A test on a real browser GPU, especially mobile (medium precision).
      - `P2` The file watcher and saving of templates are untested on Linux (CI's `nix build` has no dev tools; its Windows job runs their tests in Wine).
      - `P3` Windows: a native build there (MSVC or clang-cl); ARM64 (llvm-mingw has the target).
      - `P3` ARM Linux on a real machine with a GPU (it builds and passes the tests in a VM; needs hardware).
      - `P3` Portable Linux programs: AppImage or Flatpak when a program needs one; `shaderc` in the SDK.
      - `P3` The minimized-window pause on a desktop (owner).
      - `P3` An engine-level `TestId` for UI tests if apps want the sandbox's anchor scheme.
      - `P3` The CMake package: no shared libraries, no pkg-config file.
      - `P3` The cross-built dependencies as a nix derivation (would cache them in the store, but CI's web and Windows jobs save no store, so they are built through ccache for now).
3. **Desktop and games from one engine** (owner, 2026-12-17; input methods and Windows are under 2.4 and 2.7):
   1. *Decide early* (they shape the API; design note for the first two: `docs/design/accessibility-and-binding.md`, open questions at its end). Accessibility: the tree, actions and the macOS adapter exist, see "Accessibility"; native windows: see "Several native windows".
      - `P2` Accessibility: Windows and Linux adapters (`accesskit_windows_subclassing_adapter_new` on the HWND, `accesskit_unix_adapter_new`).
      - `P2` Accessibility: text runs for character-wise reading of text fields.
      - `P2` Accessibility: scroll actions.
      - `P2` Accessibility: live regions for status text.
      - `P2` Accessibility: a check with a screen reader in Safari and Chrome (Firefox done; CI checks Chromium's tree).
      - `P3` Accessibility: editing text fields through the page's elements (mobile screen readers type into the focused element).
      - `P2` Directional focus navigation (arrow keys and gamepad move to the nearest control in that direction, in `FocusManager` next to the Tab order).
      - `P2` Native windows: owner windows on Windows/Linux (X11 transient hint compiled, not tried; needs hardware).
      - `P2` Native windows: checking on Vulkan/OpenGL/D3D that a window not drawn into keeps its picture while another presents (checked in bgfx's Metal source only).
      - `P2` Native windows: keeping one on screen when the user resizes it or the monitors change while it is open (made windows are kept on screen, see "Several native windows").
      - `P2` Native windows: VoiceOver in a second window, by hand.
      - `P2` Native windows: frames during live resize on Windows/X11 (GLFW blocks there too; only macOS is handled).
      - `P3` Native windows: a preview of a torn-off tab following the pointer.
      - `P3` Native windows: a drop where windows overlap going to the bar in the window in front (now the first matching bar wins).
   2. *Embedding in games:*
      - `P2` The UI rendering into views the game chooses, between its own passes, instead of owning `bgfx::frame()`.
      - `P2` Rendering the UI into a texture (world-space panels, in-game screens, post effects; the partial-redraw canvas is already a render target).
      - `P2` Custom shaders per UI element (materials).
   3. *Desktop:*
      - `P1` Native file dialogs.
      - `P1` Files dropped from the OS.
      - `P1` The macOS menu bar.
      - `P1` Virtualized lists (entities only for visible rows; build on `bindEach`, see "Keyed lists"), then table widgets.
      - `P1` Per-monitor DPI changes.
      - `P1` Sharper small text (snap baseline and x-height to the pixel grid, slight stem darkening at 11-13 px on 1x screens).
   4. *Games:*
      - `P2` Gamepad input in the platform layer (buttons, sticks; drives the directional focus navigation).
4. **Persistence** (owner, 2026-12-18; design in `docs/design/persistence.md`; open points collected 2026-12-18):
   1. *Behaviour:*
      - `P2` Closed tabs come back (closing is not saved; the Gallery's closed pages reappear at the end).
      - `P2` Two running copies of an app share one file (last write wins, no locking).
      - `P3` A dialog not opened in a run loses its saved place (only used keys are written; a `store.keep(prefix)` could keep them).
      - `P3` Text fields keep only their text (not caret, selection, scroll or undo).
      - `P3` A killed process loses up to a second of changes (the file's write delay).
   2. *Not tried:*
      - `P2` Full screen and window placement on Windows/X11 (`glfwSetWindowMonitor`, frame sizes, monitor sizes in physical pixels; needs hardware).
      - `P3` Maximize and full screen of an owned (child) window such as the sandbox's Mirror on macOS (full screen may be refused for child windows).
      - `P3` The macOS full screen at start-up shows the window first, then animates into full screen.
5. **Dev mode, Inspector and templates** (owner, 2026-12-21; design, decisions and work chunks 1-18 in `docs/design/dev-mode-and-templates.md`): a dev mode switched by a function and compiled out without overhead; an Inspector in a native window (own flecs world) with dockable tabs; a select mode picking any visual in the application's UI; move/scale/rotate handles; an engine undo service; templates whose changes reach their instances at once, with named parts and compiled-in behaviors. Open:
   1. *Templates and variants* (chunks 12, 15, 18):
      - `P2` Passing an instance's or a variant's override on to its template ("apply to template").
      - `P3` Choosing another base for a variant, or another template for an instance, in the Inspector (a file can change its base).
      - `P3` A variant and its base side by side in the render view.
      - `P3` Values of undescribed components do not follow a template change (only their adding and removing).
      - `P3` Deleting a template leaves its instances as plain entities, and leaves its file.
      - `P3` A template change in code needs `templateChanged` (no automatic detection, for its cost on every `set`).
      - `P3` The preview lives in the application's world, where the application's own queries see it.
      - `P3` The other instances follow a handle dragged in the preview only at its release.
      - `P3` Entities a scene instance lacks or has more than its template are not marked in the entity tree (the detail panel lists them).
      - `P3` Deleting an entity of a template and undoing it makes new copies in the instances (their handlers and own values there are gone).
      - `P3` The parts a behavior needs are listed only when missing; the part name is typed in the detail panel (no list of expected names).
   2. *Behaviors* (chunk 14):
      - `P3` No hook for a behavior to undo what it did outside its entity when it is detached (handlers elsewhere, posted tasks).
      - `P3` A contract cannot ask for a component on a part (only that the part exists).
   3. *Template files:*
      - `P2` Comments after a file's first node are lost when a template is written (`saveTemplate` refuses unless forced; writing only the changed parts of the file would keep them and the formatting).
      - `P3` A template cannot be renamed by its file while the application runs.
      - `P3` Inherited children moved within an instance or a variant have no words in a file, nor have changes to entities without a part name (both listed as lost).
      - `P3` Fields without a description (callbacks, `PathVisual::path`) compile but do not load, and the writer cannot see them.
   4. *Theme and Assets panels:*
      - `P2` Hot reload of images and fonts the application holds (the caches keep what they loaded).
      - `P3` Text sizes reach only widgets made afterwards.
      - `P3` Themes cannot be reordered.
      - `P3` No contrast check.
      - `P3` Dragging files onto the application's windows, the entity tree, a path field or a panel in another OS window (now Details and Render in the same window); dropping sounds.
      - `P3` Zooming an image.
      - `P3` Sample texts for five scripts only (no glyph table; icon fonts show boxes).
   5. *Structure editing and detail panel* (chunks 11b, 7, 16):
      - `P3` The Inspector's panels from templates (chunk 16).
      - `P3` Moves keep the local `Transform2D` (no option to keep the place on screen).
      - `P3` Copies have no event handlers, and references in the application's undescribed components keep pointing at the originals.
      - `P3` Deleted entities stay in the world (disabled) until it ends, also when their undo step is dropped.
      - `P3` A subtree holding a native window can be moved or deleted (only the window itself is refused).
      - `P3` Copy and paste stay in the Inspector (not the system clipboard, not between runs).
      - `P3` "Add child" offers six kinds (no widgets such as Slider or Tabs, no templates yet).
      - `P3` No browser-test step for structure editing.
      - `P3` A text field's typed text as a field (it lives in `TextEditor`).
      - `P3` Arrays as rows instead of JSON.
      - `P3` Removing a widget component leaves the parts it made and adding it back makes new ones (widgets could delete their parts on removal).
   6. *Render view* (chunk 10):
      - `P3` It redraws the subtree (no render to texture, so no pixel peeking or pixel grid when zoomed in; see 3.2).
      - `P3` Panning by Space needs the focus in the view (a click there first).
      - `P3` Popups that belong to the selection but live elsewhere are not shown.
   7. *Split panes and dock space* (chunk 11):
      - `P3` The pointer shape does not change over split panes' dividers.
      - `P3` No collapsing a pane by dragging past its minimum.
      - `P3` Windows torn off a dock space's stacks are not kept across a restart (they come back docked; also the Inspector's panels).
      - `P3` The Inspector's dock has no browser-test step (the browser test runs the in-page Inspector in its docked layout).
      - `P3` No keyboard way to dock a tab.
      - `P3` The drop zones are fixed quarters (no zone markers to aim at, as some IDEs show).
      - `P3` A dock space's stacks cannot be closed as a whole (closing is per tab, via `TabCloseRequested`).
      - `P3` Tabs dropped on a turned dock's bar insert by the bar's axis (as for Tabs).
   8. *Select mode and handles* (chunks 8 and 9):
      - `P3` No keyboard way to resize or turn the selection and no screen-reader way to edit it at all (arrow keys move it); screen readers get no select mode.
      - `P3` Alt+wheel to step up and down the ancestors.
      - `P3` Texts that are not laid out are picked by their lines, with start alignment for right-to-left text approximated.
      - `P3` A skewed world transform (non-uniform scale under a turn) is outlined without its skew, and a skewed parent makes a turn follow the pointer only approximately.
      - `P3` Chrome keeps Ctrl+Shift+C for its own developer tools.
      - `P3` The pointer shape does not change over handles.
      - `P3` A laid-out entity turns about its origin only (layout owns its position, so its pivot cannot move), and Alt-scaling it scales about its origin (layout places it, so the opposite corner cannot stay).
      - `P3` Turning an in-page window makes its keep-in-view move it (its upright bounds grow).
      - `P3` An entity sized by its visual (`BoxVisual::size`, no `LayoutRect`; images excepted) can only be scaled, not resized.
      - `P3` Fit and grow axes cannot be resized by handles, except an image's fit axes (a rule's kind is never changed automatically, owner 2026-12-21; a hollow handle shows it, the detail panel changes the rule).
      - `P3` A resize the layout limits (minimum or maximum size, a shrinking row; the sandbox's layout panel cannot get narrower than its content) leaves the handle behind the pointer, and a percent rule is exact only while the rule alone decides the size.
      - `P3` On a small entity the handles overlap and cover it, so its move area and pivot are hard to reach (no minimum spacing, no handles outside small entities).
      - `P3` On the web, handles under the in-page Inspector cannot be reached (presses there are the Inspector's).
6. **Licences** (owner, 2026-12-22; "Licences" in the notes):
   1. *Notices not collected yet* (`P1` before any program or the SDK is given away):
      - `P2` The Rust crates in accesskit-c, the libraries Tracy bundles, the API headers bgfx bundles.

Out of scope for now: font hinting (sharper small text is approached differently, 3.3); an asset pipeline.
