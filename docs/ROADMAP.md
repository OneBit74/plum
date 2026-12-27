# PLUM roadmap

Open points only (owner, 2026-12-17): when an item is finished, delete it here and describe what was built in `docs/NOTES.md`. Linked from `HANDOFF.md`; quoted section names ("Rendering", ...) are sections of `docs/NOTES.md`; history in git. Item numbers stay as they are: the notes and design documents refer to them.

Priorities (owner, 2026-12-23: PLUM is to be portable, for desktop and games; desktop comes first). Every point has one tag; `grep P1 docs/ROADMAP.md` gives the work list:

- `P1`: next. Bugs, protecting the architecture, what desktop programs need, and the Inspector's main path: pick, change, undo, save to the template (owner, 2026-12-26: a main reason to choose PLUM).
- `P2`: after that. Other platforms, games, larger gaps. "Needs hardware": waits for a machine, not for code.
- `P3`: when someone needs it.

The owner tries new features by hand in the desktop sandbox on the Mac as they are added (2026-12-23), so that is not tracked here. Hand checks listed below are those the sandbox on the Mac does not cover.

1. **Weaknesses and risks** (project analyses 2026-12-16 and 2026-12-22, added by the owner; the other points of the first are done):
   1. *Scene pass:*
      - `P3` It is plain recursion.
   2. *Coverage gaps:*
      - `P2` The rounded-corner and shadow GPU tests ran on Metal and software Vulkan only (needs hardware).
      - `P2` No real browser/mobile GPU test (see 2.7).
      - `P2` The Windows build never ran on a real PC (see 2.7).
   3. *Bugs* (found by an analysis of the public API's thread safety, 2026-12-27):
      - `P1` `UiPoster::post` during or after shutdown uses the freed window: the queue outlives the world and keeps the wake function, which holds a plain `IWindow*` (the template, the examples, the sandbox and the guide do it so, with detached workers). `setUiWakeup(world, {})` first does not help, as `post()` calls its copy outside the lock (both seen with ASan and a stand-in window). Idea: the world's end closes the queue, and waking happens under a lock of its own that closing and `setUiWakeup` take too, as `AccessKitWindow` does.
      - `P1` `UiPoster::post` after the world's end keeps every action until the last poster goes, and they are destroyed on that thread: one with the last `ImageHandle` or `FontHandle` calls the renderer from there. Idea: a closed queue drops its actions on the UI thread and takes no more.
      - `P1` `runPosted`: when an action throws, those posted after it are lost. To decide: what happens to them and to the exception.
      - `P1` `State::version()` does not assert the thread as the other accessors do.
   4. *Threads* (same analysis; one UI thread and `UiPoster` stay the design):
      - `P1` Guide: a section on threads. What may be called from any thread (`UiPoster::post`, `IWindow::wake` while the window exists, `sendMessage`, `setMessageHandler`) and that all else is the UI thread's; posted work waits while no window is visible, so a worker that waits for an answer waits too; whether `decodeImage` and `makeImage` may run on workers (they look safe; to be checked).
      - `P1` Headers: `IWindow`, `IRenderer`, `IClipboard`, `IUrlOpener`, the caches and `UiSystem` do not say that they belong to the UI thread, nor `ImageHandle::id()` that it may load a file and upload it although it is `const`.
      - `P1` The message handler: say that it may run on several threads at once and still run when `setMessageHandler` returns; the guide's example writes to its log without a lock.
      - `P1` Tests for posting during shutdown and after the world's end, and a ThreadSanitizer lane in `tools/check.sh` (only ASan and UBSan now; flecs is not instrumented).
2. **Open points** (collected 2026-12-13 at the owner's request):
   1. *Widgets:*
      - `P2` Tree view: expanding, collapsing and moving as actions of VoiceOver (AccessKit's macOS adapter passes on neither Expand/Collapse nor custom actions, no adapter the latter; the engine's nodes have them, the keys work).
      - `P3` List view: rows of different heights.
      - `P3` Browser-test steps for the Gallery, submenus and tab dragging.
      - `P3` Menu bar: a template saved from a bar that the Mac's menu bar shows is `Hidden` (the bar hides it meanwhile).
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
   3. *Performance.* (c) is about making instances of templates (collected 2026-12-22, owner; a profile of `instantiate` with `bench/template_bench`, before references were remapped without JSON, 2026-12-23; compare its instruction counts, not times):
      - `P3` (c) Components are set on a copy one by one, each moving the entity to another flecs table: about a third; adding them at once needs the observers to see them in the right order, so only when making instances is too slow (0.2 ms for 12 entities, 2026-12-23).
      - `P3` Draw-call reduction for speed only if measurements call for it (measured 2026-12-16: not needed; option in "Rendering": a shared box/image shader; reordering by overlap: 8.6, for the drawing order).
      - `P3` Per-rect view rects instead of scissors and damage for order-only changes (see "Rendering").
   4. *Text and input:*
      - `P2` Input methods: typing real Japanese, Pinyin and Korean, dead keys and the candidate list's place by hand, on the Mac and in Safari and Firefox.
      - `P2` Input methods: trying Windows on a PC (needs hardware).
      - `P2` Input methods: typing with IBus and Fcitx 5 on an X11 desktop by hand (the `linux` lane has a small input method of its own).
      - `P3` Input methods: Fcitx 5 offers XIM's composed text only when told to in its settings; talking to it over D-Bus would do without (and serve Wayland).
      - `P2` Input methods: a check with a screen reader on the web (the textarea speaks for the field).
      - `P3` Input methods: converting accepted text again (the system asking for the text around the caret).
      - `P2` Touch: trying it by hand in Safari on an iPhone and Chrome on Android (needs hardware; only Chrome with made-up touches ran it). In the sandbox's fields Name, Note, Notes and PIN: (1) a tap opens the keyboard, also after "Done" or Back closed it; (2) Backspace, also held, Enter, suggestions and corrected words, a swiped word; (3) a field in the lower half stays visible above the keyboard, and the picture is back in its place afterwards, also after turning the phone; (4) from Name to PIN and back the keyboard stays, and a tap beside the fields closes it; (5) nothing offers to save the PIN; (6) Japanese or Chinese input, and a tap into the field while composing. On the Gallery's Scrolling page: (7) two fingers on the pad zoom and move what it shows, which stays under them, and the page itself never zooms; and (8) a long press on a row of the sandbox's list opens its menu, without the browser's own menu or selection.
      - `P3` Touch: the kind of keyboard per field (numbers, an e-mail address), and what its Enter key says.
      - `P3` Touch: the keyboard in a page that shows the program in a frame, as the tutorial's versions do: the frame does not learn how much of it the keyboard covers.
      - `P3` Touch: dragging what has a context menu in a list that scrolls the same way (the menu comes instead; phones let go of it once the finger moves on), `detail::FingerDrags` for programs, touch screens on the desktop (GLFW reports none; not looked at).
   5. *Paths:*
      - `P3` A self-intersecting translucent stroke blends twice where it crosses.
      - `P3` Antialiased edges for bent images (the strip uses the image's own edges).
      - `P3` A browser-test step for the Gallery's Paths page.
   6. *Rendering:*
      - `P2` Linear blending (`ColorBlending::Linear`, opt-in): a look at it on real Vulkan and OpenGL drivers (needs hardware).
      - `P3` Linear blending: themes with alpha values made for it (shadows and the dimming behind modals are fainter), and a `ColorPicker` field that shows the picked colors.
      - `P3` Per-corner theme radius roles (the sandbox card's header takes `windowRadius` once, so it does not follow theme changes).
      - `P3` Exact Gaussian shadow corners (the distance-based blur is a little fuller outside corners).
   7. *Platforms and testing* (Windows: cross-compiled, tests in Wine; see "Platform and web"):
      - `P2` Windows: how the icon looks in Explorer and the task bar, and output in real terminals (cmd, PowerShell, Windows Terminal), tried in Wine only (needs hardware).
      - `P2` Windows: trying it on a real PC, Vulkan and OpenGL (needs hardware).
      - `P2` Windows: Direct3D 11 has never run (Wine on the Mac offers it only feature level 9_3): the GPU tests on a PC (`-DPLUM_BUILD_GPU_TESTS=ON -DPLUM_GPU_TEST_BACKENDS=direct3d11`, with `PLUM_SHADERC_D3D` for their materials; the fonts' path is compiled in), the sandbox with `PLUM_BGFX_RENDERER=direct3d11`, and then whether it or Vulkan should be the default (needs hardware).
      - `P2` Portable Linux programs (`linux-portable`): trying them on a PC with a GPU and a desktop (needs hardware).
      - `P2` Portable Linux programs: the menu entry and the icon of their windows on real desktops, GNOME and KDE (needs hardware).
      - `P2` Kept frames and partial redraws on Vulkan/OpenGL/X11 with real drivers and a compositor (the `linux` lane has software ones; needs hardware).
      - `P2` Native Wayland (`PLUM_WINDOW_SYSTEM=wayland`): trying it on GNOME and KDE with a GPU: title bars (libdecor), moving between monitors of different scales, owner windows, clipboard, dropped files, key repeat, minimized and covered windows (the program goes on, pauses once the compositor says so, comes back with its current picture) and smooth animation at the monitor's rate (needs hardware); then whether it becomes the default there.
      - `P3` Native Wayland: input methods (`zwp_text_input_v3`; GLFW has none).
      - `P3` Native Wayland: dragging a torn-off tab into another window (`xdg_toplevel_drag_v1`, or as a drag and drop of the system's).
      - `P3` Native Wayland: the parent of file dialogs (`xdg_foreign`).
      - `P3` Portable Linux programs: native Wayland. GLFW and bgfx load its libraries at run time, but building them needs `wayland-scanner` and the headers in the toolchain, and a check on a system without Wayland.
      - `P2` The web build on a phone's GPU (medium precision; `PLUM_WEB_GPU=1` covers this machine's; needs hardware).
      - `P2` Windows on ARM (owner, 2026-12-26: portability is PLUM's main selling point), on an ARM PC: the ARM64 sandbox and the GPU tests there (`-DPLUM_BUILD_GPU_TESTS=ON`), on Vulkan and Direct3D 11, and the x86_64 sandbox, which Windows emulates (needs hardware). The build, the SDK and the tests without a window exist, see "Platform and web".
      - `P2` Windows on ARM: `release.yml`'s jobs for it have not run on GitHub yet (`gh workflow run release.yml` after the next push).
      - `P3` Windows: a native build there (MSVC or clang-cl).
      - `P3` ARM Linux on a real machine with a GPU (it builds and passes the tests in a VM; needs hardware).
      - `P3` macOS bundles: signing with a Developer ID and notarizing were never tried for real (`plum_sign_mac_app`; needs a paid Apple account).
      - `P3` Portable Linux programs: AppImage or Flatpak when a program needs one; `shaderc` in the SDK.
      - `P3` The minimized-window pause on a desktop (owner).
      - `P3` An engine-level `TestId` for UI tests if apps want the sandbox's anchor scheme.
      - `P3` The CMake package: no shared libraries, no pkg-config file.
      - `P3` The cross-built dependencies as a nix derivation (would cache them in the store, but CI's web and Windows jobs save no store, so they are built through ccache for now).
3. **Desktop and games from one engine** (owner, 2026-12-17; input methods and Windows are under 2.4 and 2.7):
   1. *Decide early* (they shape the API; design note for the first two: `docs/design/accessibility-and-binding.md`, open questions at its end). Accessibility: the tree, actions and the adapters exist, see "Accessibility"; native windows: see "Several native windows".
      - `P2` Accessibility: hearing PLUM programs with Narrator, NVDA or JAWS on Windows and Orca on a Linux desktop (needs hardware; tests ask over UI Automation in Wine and over AT-SPI in a VM). Pressing a button and reading a field's value over UI Automation too: `accessibility_win32` checks them on a real Windows only.
      - `P2` Accessibility: hearing VoiceOver read text fields by character, word and line (by hand; Gallery, Screen reader page).
      - `P3` Accessibility: reading text fields by character on the web: ARIA has no text runs, a browser reads the content of a real field. The `<textarea>` input methods type into (empty now, the field's text is its description) would hold the field's text and selection, kept in step both ways; goes with editing through the page's elements (below).
      - `P2` Accessibility: hearing VoiceOver go through a long list, tree and table past the rows that exist (by hand; Gallery, Lists page, 10000 rows).
      - `P3` Accessibility: a reader's cursor past the last existing row on the web, where a page hears nothing of a reader's scrolling (the lists' keys go on; perhaps an element behind the last row that asks for more when the cursor comes to it).
      - `P2` Accessibility: hearing a live region with VoiceOver and in a browser (Gallery, Screen reader page).
      - `P2` Accessibility: a check with a screen reader in Safari and Chrome (Firefox done; CI checks Chromium's tree).
      - `P3` Accessibility: editing text fields through the page's elements (mobile screen readers type into the focused element).
      - `P2` Native windows: how owner windows stack and minimize on a real Windows and Linux desktop (the owner is set and tested in Wine; needs hardware).
      - `P2` Native windows: checking with real drivers and on D3D that a window not drawn into keeps its picture while another presents (`WindowContentTest` checks it with software Vulkan and OpenGL on X11; needs hardware).
      - `P2` Native windows: unplugging a monitor with windows on it, by hand (needs hardware: a second monitor).
      - `P2` Native windows: VoiceOver in a second window, by hand.
      - `P2` Native windows: how smooth moves and live resize look on a Windows PC (frames come from a timer meanwhile; tested in Wine) and on X11, which does not block (needs hardware).
      - `P3` Native windows: a preview of a torn-off tab following the pointer.
      - `P3` Native windows: a drop where windows overlap going to the bar in the window in front (now the first matching bar wins).
   2. *Embedding in games:*
      - `P3` An embedded UI in a part of the host's frame buffer (split screen; now all of it), and input methods and screen readers for a host without an `IWindow`.
      - `P3` UI in textures: mipmaps, for screens seen much smaller than they are; input methods and screen readers for a `UiTexture` (now only windows have them).
      - `P3` Materials (custom shaders): shaders reloaded while the program runs (now the next build takes them), a second image, and names of their own for the parameters in the Inspector (now `p0` to `p3`).
   3. *Desktop:*
      - `P3` Files dropped from the OS: a highlight on the target while they are held over it (GLFW reports only the drop; needs own code per system).
      - `P3` Tables and lists: rows of different heights.
      - `P2` Per-monitor DPI on a Windows PC with two monitors of different scales: dragging a window across, opening one on the other monitor, its smallest size there (needs hardware; Wine has one scale for all).
      - `P3` Per-monitor scale on X11: the scale is read once at start there; native Wayland has it.
   4. *Games:*
      - `P2` Trying real gamepads (needs hardware; only made-up states were tested): Xbox and PlayStation pads on macOS, Windows, Linux and in a browser, connecting and pulling one out while the program sleeps, how the stick's repeat and dead zones feel. Try the Keys window in the sandbox.
4. **Persistence** (owner, 2026-12-18; design in `docs/design/persistence.md`; open points collected 2026-12-18):
   1. *Behaviour:*
      - `P3` A dialog not opened in a run loses its saved place (only used keys are written; a `store.keep(prefix)` could keep them).
      - `P3` Text fields keep only their text (not caret, selection, scroll or undo).
      - `P3` A killed process loses up to a second of changes (the file's write delay).
   2. *Not tried:*
      - `P2` Full screen and window placement on Windows/X11 with several real monitors (`window_system_test.cpp` covers one, in Wine and on X11 with openbox; needs hardware).
      - `P3` Maximize and full screen of an owned (child) window such as the sandbox's Mirror on macOS (full screen may be refused for child windows).
      - `P3` The macOS full screen at start-up shows the window first, then animates into full screen.
5. **Dev mode, Inspector and templates** (owner, 2026-12-21; design, decisions and work chunks 1-18 in `docs/design/dev-mode-and-templates.md`): a dev mode switched by a function and compiled out without overhead; an Inspector in a native window (own flecs world) with dockable tabs; a select mode picking any visual in the application's UI; move/scale/rotate handles; an engine undo service; templates whose changes reach their instances at once, with named parts and compiled-in behaviors. Open:
   1. *Templates and variants* (chunks 12, 15, 18):
      - `P3` Choosing another base for a variant, or another template for an instance, in the Inspector (a file can change its base).
      - `P3` Template groups: what an instance in the scene changed on a part the other version lacks is lost, and the place of what was added between its parts can change (instances in templates keep both).
      - `P3` Values of undescribed components do not follow a template change (only their adding and removing).
      - `P3` Deleting a template leaves its instances as plain entities, and leaves its file.
      - `P3` A template change in code needs `templateChanged` (no automatic detection, for its cost on every `set`).
      - `P3` The preview lives in the application's world, where the application's own queries see it.
      - `P3` Entities a scene instance lacks or has more than its template are not marked in the entity tree (the detail panel lists them).
      - `P3` Deleting an entity of a template and undoing it makes new copies in the instances (their handlers and own values there are gone).
      - `P3` Two entities added to an instance that refer to each other cannot be applied to the template (neither can go first).
   2. *Behaviors* (chunk 14):
      - `P3` No hook for a behavior to undo what it did outside its entity when it is detached (handlers elsewhere, posted tasks).
      - `P3` A contract cannot ask for a component on a part (only that the part exists).
   3. *Template files:*
      - `P3` A template cannot be renamed by its file while the application runs.
      - `P1` Inherited children moved within an instance or a variant have no words in a file (listed as lost).
      - `P3` Fields without a description (callbacks, `PathVisual::path`) compile but do not load, and the writer cannot see them.
   4. *Theme and Assets panels:*
      - `P3` A file that could not be loaded when it was asked for does not show once it is there or repaired (hot reload follows only what was loaded).
      - `P3` Hot reload follows the folder the program reads: on Windows and in portable Linux builds the build's copy, not the source tree.
      - `P3` Text sizes reach only widgets made afterwards.
      - `P3` Themes cannot be reordered.
      - `P3` No contrast check.
      - `P3` Dragging files onto the application's windows, the entity tree, a path field or a panel in another OS window (now Details and Render in the same window); dropping sounds.
      - `P3` Zooming an image.
      - `P3` No glyph table of a font (a font that no sample text fits shows its first 40 characters).
   5. *Structure editing and detail panel* (chunks 11b, 7, 16):
      - `P3` The Inspector's panels from templates (chunk 16).
      - `P3` Moves keep the local `Transform2D` (no option to keep the place on screen).
      - `P3` Copies have no event handlers, and references in the application's undescribed components keep pointing at the originals.
      - `P3` Deleted entities stay in the world (disabled) until it ends, also when their undo step is dropped.
      - `P3` A subtree holding a native window can be moved or deleted (only the window itself is refused).
      - `P3` Copy and paste stay in the Inspector (not the system clipboard, not between runs).
      - `P3` "Add child" offers no lists and tables (their rows come from code; it would have to make some up).
      - `P3` No browser-test step for structure editing.
      - `P3` A text field's typed text as a field (it lives in `TextEditor`).
      - `P3` Arrays as rows instead of JSON.
      - `P3` Removing a widget component leaves the parts it made on the screen, without effect; adding it back uses them again (widgets could delete their parts on removal).
      - `P3` Several entities are selected in the trees only: Ctrl+click and Shift+click in the application's window and in the render view select one, as any click.
      - `P3` Pinned panels are not kept across a restart (entity ids do not last).
   6. *Render view* (chunk 10):
      - `P3` It redraws the subtree (no render to texture, so no pixel peeking or pixel grid when zoomed in; see 3.2).
      - `P3` Panning by Space needs the focus in the view (a click there first).
      - `P3` Popups that belong to the selection but live elsewhere are not shown.
   7. *Split panes and dock space* (chunk 11):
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
      - `P3` A mouse's back and forward buttons for the Inspector's back and forward (`PointerState` does not have them).
      - `P3` Texts that are not laid out are picked by their lines, with start alignment for right-to-left text approximated.
      - `P3` A skewed world transform (non-uniform scale under a turn) is outlined without its skew, and a skewed parent makes a turn follow the pointer only approximately.
      - `P3` Chrome keeps Ctrl+Shift+C for its own developer tools.
      - `P3` A laid-out entity turns about its origin only (layout owns its position, so its pivot cannot move), and Alt-scaling it scales about its origin (layout places it, so the opposite corner cannot stay).
      - `P3` Turning an in-page window makes its keep-in-view move it (its upright bounds grow).
      - `P3` An entity sized by its visual (`BoxVisual::size`, no `LayoutRect`; images excepted) can only be scaled, not resized.
      - `P3` Fit and grow axes cannot be resized by handles, except an image's fit axes (a rule's kind is never changed automatically, owner 2026-12-21; a hollow handle shows it, the detail panel changes the rule).
      - `P3` A resize the layout limits (minimum or maximum size, a shrinking row; the sandbox's layout panel cannot get narrower than its content) leaves the handle behind the pointer, and a percent rule is exact only while the rule alone decides the size.
      - `P3` On the web, handles under the in-page Inspector cannot be reached (presses there are the Inspector's).
6. **Going public** (owner, 2026-12-24: the repository becomes public; first everything someone needs who sees PLUM for the first time). 4, then 6 (1, the engine pieces, 2, the tutorial app, 3, its lessons, and 5, the README, the files for contributors and their CI, are done).
   4. *Getting PLUM* (owner: nix with a binary cache, and prebuilt SDKs):
      - `P1` The binary cache: `new-project.yml` has to run on GitHub once (`gh workflow run new-project.yml`). It looks on a clean machine of each system whether a new project's `nix develop` would compile anything.
   6. *The step itself:*
      - `P1` The hosted jobs for a pull request from a fork (never run; all others have passed).
      - `P1` After it is public and before it is announced: CI, cache, pages and release `v0.2.0` checked from outside, on clean systems, and by a C++ programmer new to PLUM.
7. **Tutorial: part three** (owner, 2026-12-24):
   - `P3` Lessons on shaders of your own, games, embedding.
8. **Render path** (review of the way from the scene to the window, and what other UI engines have that PLUM lacks, 2026-12-27; owner: on the roadmap as one group). Times: one Mac, Metal, release, other work running; "probe": a program of its own that is not kept, 3840x2160 pixels. Order of work: 1, then 2, 3 and the images of 5.
   1. *Found on the way* (small):
      - `P1` `warnOnce` in `bgfx_renderer.cpp` has one flag for all messages: the first warning silences every other one. One flag per message.
      - `P1` `computeDamage` compares every changed quad with every unchanged opaque one: 3.6 ms with 2000 of each, 20 ms with 5000, 76 ms with 10000 (probe, a made-up worst case). Idea: look at the largest opaque quads only, or find them by a grid.
      - `P2` The frame rate limit is 120 by default, so screens with 144 or 240 Hz do not get every frame. Idea: the screen's own rate.
      - `P2` A lost GPU (driver reset or update): no code for it was found, and a fatal error of bgfx ends the program. To check first: what bgfx reports on each backend.
      - `P3` A batch's vertices are copied again for each redrawn area it reaches (up to 8). Idea: once per batch, submitted with another scissor.
   2. *Layers: a subtree drawn as one picture.* A fading panel now needs every color changed, and what overlaps in it shows through:
      - `P1` Opacity of a subtree. Idea: texture surfaces (they have damage of their own) taken from a pool, only where something in the subtree overlaps.
      - `P2` Blur of what is behind an element (backdrop), and blur and color filters of a subtree. Damage has to grow by the blur's reach.
      - `P2` Masks: clipping by a path or an image's alpha (clips are rectangles and rounded rectangles now).
      - `P3` Blend modes (multiply, screen, ...).
   3. *Text and fonts:*
      - `P1` Color emoji: glyphs are loaded as outlines only. To decide: which formats (COLR layers fit Slug; bitmap fonts need the image atlas) and which font programs ship.
      - `P2` Fonts of the system: finding one by name, and as fallback for scripts a program has no font for.
      - `P2` Variable fonts: setting their axes (weight, width, optical size).
   4. *Cost by what changed, not by the size of the scene.* Every drawn frame walks the scene and builds, sorts and hashes the whole draw list. `ui_bench`, CPU per frame, rows that all exist: 0.9 ms with 1516 entities, 4.2 with 7116, 46 with 70116 (of these: draw list 22, pointer 11, world transforms 9). Virtual lists are not affected:
      - `P2` Skipping subtrees that are out of view, and keeping the draws of those that did not change.
      - `P2` World transforms only below what moved.
      - `P2` Picking by a spatial index.
   5. *Work beside the UI thread* (one UI thread stays the design, see 1.4):
      - `P1` Images read, decoded and given mipmaps on a worker, with a placeholder until then; now on the UI thread, also in the middle of drawing (`ImageHandle::id()`). 12 megapixels: 36 ms for mipmaps and upload, without decoding (probe).
      - `P3` A render thread: bgfx runs on the UI thread, so waiting for vsync holds up input there. A larger change; measure the delay from input to picture first.
   6. *Drawing order:*
      - `P2` Scene order at equal z. Now boxes, text, path fills and images draw in this order whatever the scene's (guide, `DrawOrder`), and a z for each of 2000 cards makes 6000 draw calls of 3 (`endFrame` 1.3 -> 3.4 ms, probe). Idea: batches chosen by overlap, so that only quads that overlap keep their order. Changes pictures of programs that rely on today's order.
   7. *Overdraw:*
      - `P2` Quads fully covered by opaque ones are drawn all the same: about 0.5 ms of GPU time for each opaque layer over the window (probe). The draw list knows the opaque areas already (damage).
   8. *Colors, gradients and images:*
      - `P2` Gradients with more than two colors, at any angle, radial and conic (now two colors, across or down).
      - `P2` New pixels for an existing image (video, camera, plots); now only by removing and adding it.
      - `P3` Inset shadows.
      - `P3` Wide gamut (Display P3) and HDR: canvases and windows are RGBA8 in sRGB.
      - `P3` Compressed textures (BC7, ASTC).
   9. *Measuring:*
      - `P2` The text shader on an integrated GPU and a phone (needs hardware). On the Mac 22900 glyphs over the whole window take about 2.6 ms of GPU time (probe). If it is slow there: a glyph atlas for small text.
      - `P2` A benchmark with limits in the checks, so that a slower render path is noticed (`ui_bench` is run by hand). Counts (draw calls, quads, instructions) rather than times on shared machines.

Out of scope for now: font hinting (small text is fitted to the pixel rows instead, see the notes, "Text"); an asset pipeline.
