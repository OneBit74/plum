# Design note: several native windows

Status (2026-12-17): accepted by the owner with the decisions below and implemented in
the order at the end (docs/NOTES.md, "Several native windows"; the guide, "Native windows").
Differences from this proposal: requests of torn-off tabs go to the Tabs they came from
(`TabsOrigin`, `request.tabs`), as the app cannot attach handlers to a Tabs the engine makes
inside a handler; tear-off detection happens at the release (no insertion mark while
hovering another bar, an accent outline once a tab is far enough out); occluded windows
(macOS) count as having lost their content when they show again.

## Owner's decisions (2026-12-17)

1. **One world** for all windows: a native window is an entity whose subtree it shows.
2. **The web:** a native window becomes an in-canvas window there.
3. **Scope:** the first version includes **tear-off tabs** (drag a tab out of its bar into a
   new window, and back into a bar).
4. **Owner windows** on macOS in the first version; Windows/Linux with their ports.

Today one OS window holds everything: `IWindow` is a Fruit singleton, `BgfxRenderer` draws
into the swap chain bgfx was initialized with, `Application` loops over that window, and
`UiSystem::update(root, input, renderer)` handles one root with one pointer, one focus and
one accessibility tree. In-app windows (`makeWindow`) are stacking contexts inside it.

Desktop applications need more: dialogs that may leave the main window (a preferences
window, a file's properties), tool panels on a second monitor, tear-off tabs. Games rarely
need it (an editor or a debug view does).

## What has to change, layer by layer

### Platform: a window system

- New Fruit service `IWindowSystem` (bound by `getWindowComponent()` with the main
  `IWindow`): `createWindow(WindowConfig) -> std::unique_ptr<IWindow>`, `pollEvents()`,
  `waitEvents(timeout)`, `wake()`. It owns GLFW (init/terminate once; today each
  `GlfwWindow` does it, which only works for one).
- GLFW polls all windows at once (`glfwPollEvents`), so polling moves to the system: one
  poll, then every live window hands its collected input over. `IWindow::pollEvents()` stays
  for one-window programs and tests.
- `IWindow` gains what dialogs and panels need: `position()`/`setPosition()` (screen
  coordinates), `setSize()`, `setTitle()`, `show()`/`hide()`, `focus()`,
  `requestClose()`/`closeRequested()`. `WindowConfig` gains `position`, `resizable`,
  `decorated`, `floating` (stays above other windows) and an optional owner window.
- Owner windows (a tool panel staying above its document window and minimizing with it) are
  not in GLFW: macOS `-[NSWindow addChildWindow:ordered:]`, X11 `WM_TRANSIENT_FOR`, Wayland `xdg_toplevel.set_parent` (a patch), Win32
  owner `HWND`. macOS first (in `glfw_native.cpp`), the others with their platform ports.

### Rendering: one context, one surface per window

- One bgfx context and one `IRenderer` keep sharing fonts, images and shaders (uploaded
  once, used by every window).
- New: surfaces. `SurfaceId addSurface(IWindow&)` creates a swap-chain frame buffer
  (`bgfx::createFrameBuffer(SwapChain)`, resized with `bgfx::updateSwapChain`);
  `removeSurface(id)`. The main window is surface 0 (bgfx's init swap chain), so
  one-window programs do not change.
- A frame: `beginFrame()`, then per window `beginSurface(id, size, scale)`, draws,
  `endSurface()`, then `endFrame()` (one `bgfx::frame()` for all windows). Each surface
  keeps its own partial-redraw canvas, damage history and kept-frame decision; a window
  whose content did not change is not drawn into at all, and `bgfx::frame()` is skipped
  only when no window changed.
- Views: bgfx has at most 256. Today layer N uses view 1 + N (layers below 254). With
  several windows, each surface takes views only for the layers it uses that frame
  (compacted), plus a clear and a present view; the limit becomes 256 views per frame over
  all windows, far beyond real UIs.

### ECS: a window is an entity

- `NativeWindow{config}` on an entity: its subtree is shown in its own OS window. The entity
  is that window's root (layout roots, stacking, picking and drawing work under it exactly
  as under the scene root today). Created with `makeNativeWindow(world, WindowStyle,
  NativeWindowOptions)`; deleting the entity closes the window.
- `UiSystem` keeps per native window what it keeps once today: the `IWindow`, the surface,
  a `PointerInteraction`, `FocusManager`, `ScrollInteraction` and the accessibility sender.
  `UiSystem::update(seconds)` polls and updates every window; `UiSystem::draw()` draws them.
  The existing `update(root, input, renderer)` stays for one-window programs.
- Focus: one focused entity per window (each window remembers its own, as browsers do);
  keys go to the window the OS focused. `Focused` stays a tag, at most one per window.
- Popups (dropdown lists, context menus, tooltips) open inside their owner's window; they
  are clipped to it (a list near the bottom edge flips up, as now).
- Modals: a `Modal` on a native window blocks pointer and key input to every other window of
  the program (application-modal, like native dialogs); focus returns to the window and
  control it came from.
- Closing: the OS close button emits `CloseRequested{CloseReason::WindowButton}` on the
  window's entity; nothing closes by itself (as tabs and modals). Closing the main window
  ends the program, as today.
- Moving content: re-parenting an entity under another window's root moves it there (layout,
  stacking and drawing follow; it loses focus). Tear-off tabs build on it.
- Tear-off tabs (`Tabs::detachable`): dragging a tab past a distance outside its bar's
  window emits `TabDetachRequested{index, screenPosition}`; `detachTab(tabs, index, at)`
  moves label and page into a new native window holding a one-tab `Tabs` (the app decides,
  as for closing; the default observer the sandbox uses just calls it). Dragging that
  window's tab over another `detachable` bar of the same `dropKind` shows an insertion
  mark and on release moves it back (`TabAttached`). Needs the pointer in screen
  coordinates across windows (the window system tracks which window the pointer is in).
- States and bindings need nothing: they are world-wide and window-free.
- Accessibility: one AccessKit adapter per OS window (`IAccessibility` per window, made by
  the window system), one tree per window root.

### Application loop

- `Application` polls the window system once per frame, then updates and draws all windows.
  On-demand frames: input in any window, or a frame request, wakes the loop; quiet windows
  cost little (cached layout, nothing drawn). Frame-rate limits follow the focused window.
- Hidden or minimized windows are skipped; the loop sleeps when all windows are invisible.

### The web

A browser page has one canvas. Proposal: on the web a `NativeWindow` becomes an in-canvas
window (the same as `makeWindow`: stacking context, title bar to drag, close button),
so the same application code runs in both places. `nativeWindowsAvailable(world)` tells the
two apart where it matters.

## Order of work (each a commit with tests, guide and sandbox)

1. Window system: GLFW owned once, several `GlfwWindow`s, one poll; position/size/title.
2. Renderer surfaces: swap chains, per-surface canvas/damage/views; a GPU test drawing two
   hidden windows and comparing each with a one-window drawing.
3. `NativeWindow` + per-window input, focus and drawing in `UiSystem`; close requests.
4. Application-modal dialogs; popups inside their window.
5. Accessibility per window.
6. Tear-off tabs.
7. The web fallback.
8. Sandbox: an "Inspector" tool window showing the Settings States (two-way, across
   windows), a native "About" dialog, detachable Gallery tabs; browser test of the
   fallback.

## Questions that were open (answered above)

One world or one per window; the web; tear-off tabs in the first version; owner windows.
