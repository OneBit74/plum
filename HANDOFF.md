# Engine: handoff to Claude Code

Read this first. It covers what the project is, what exists, what has **not** been verified, and what to do next.

## Goal

A cross-platform **2D engine**. Primary rendering needs: text, boxes, custom shaders, transparency.

- Long-term targets: Linux, Windows, macOS, x86, ARM, WebGL (this is why bgfx was chosen).
- Immediate target: **Linux x86_64 with GCC 16**. C++26 tooling is still maturing; broaden later.

## Chosen stack (decided by the owner, do not swap without asking)

| Concern | Choice |
|---|---|
| Language | C++26 (GCC 16 first) |
| Build / env | CMake (3.28+), nix flake |
| Rendering | bgfx (nix package built via bgfx.cmake, includes shaderc) |
| Windowing | GLFW 3.4 |
| Math | glm |
| ECS | flecs (v4 API) |
| Profiling | Tracy |
| Module composition | Google Fruit (dependency injection) |
| Tests | gtest / gmock |
| Text rendering | **Slug algorithm** (GPU Bezier-curve text), not an MSDF atlas |

Fruit, flecs and bgfx are **not in nixpkgs**. `nix/fruit.nix`, `nix/flecs.nix` and `nix/bgfx.nix` build them from pinned flake inputs with the same GCC 16 stdenv as the engine. bgfx.cmake FetchContents bx/bimg/bgfx, which the nix sandbox forbids, so those three are separate flake inputs pinned to the commits the locked bgfx.cmake declares; bump all four together. The bgfx package is a release build and installs a CMake package (`bgfx::bgfx`, `bgfx::shaderc`, `bgfxToolUtils.cmake`).

## Current state: builds and tests pass (Step 1 done, 2026-12-12)

Verified on NixOS x86_64 with GCC 16.2, CMake 4.5: `nix develop` + presets build warning-free, `ctest` passes (3 tests), `nix build` succeeds (runs the tests in the sandbox), and the sandbox opens a window cleared to the expected color (checked by the owner).

Layout:

```
flake.nix              nix flake: dev shell, package, checks; inputs: nixpkgs-unstable, bgfx-cmake, bx/bimg/bgfx-src, fruit-src, flecs-src
nix/fruit.nix          Fruit package (FRUIT_USES_BOOST=OFF, tests off)
nix/flecs.nix          flecs package (v4.2.0, shared)
nix/bgfx.nix           bgfx + bx + bimg + shaderc (release, static libs, CMake package)
CMakeLists.txt         root; options ENGINE_BUILD_SANDBOX/TESTS/ENABLE_PROFILING/WARNINGS_AS_ERRORS
CMakePresets.json      presets: debug, release (Ninja, build/<preset>)
cmake/EngineTargets.cmake       warnings + engine_target_defaults()
cmake/EngineDependencies.cmake  find_package deps; Fruit located by hand (it ships no CMake/pkg-config file)
engine/core      INTERFACE lib: profiling.hpp macros, links glm + Fruit (+ Tracy), requires cxx_std_26
engine/platform  IWindow, WindowConfig, FramebufferSize, NativeWindowHandle; GLFW impl; Fruit component
engine/render    IRenderer; bgfx impl (clear color only); Fruit component
engine/ecs       INTERFACE lib: Transform2D component (flecs + glm)
engine/text      FontFace (FreeType), Slug font data, UTF-8, text layout (CPU only)
engine/assets    IImageCache / IFontCache (Fruit services): cached loading, ref-counted handles
engine/app       Application main loop, depends on interfaces only
sandbox/         composition root (Fruit injector), opens a window and clears it
tests/           gmock mocks, Application loop tests, flecs/glm smoke test
```

Architecture decisions to preserve:

- **Fruit for services, not entities.** Window, renderer, font manager, asset loader are Fruit components. Per-entity data lives in flecs.
- **Interface/impl split.** Each module has an `*_api` INTERFACE target with the abstract interface, and an impl target with the third-party dependency. Tests link only the api targets, so they need no GPU or window.
- **C++26 is requested per target** through `engine_core` (`cxx_std_26`), never via a global `CMAKE_CXX_STANDARD`, so bgfx keeps its own standard.
- **Profiling goes through `ENGINE_*` macros** (`core/profiling.hpp`). They compile to nothing when Tracy is absent (needed for the web build).
- Injection style: constructors use `INJECT(Class(Dep* dep))` with pointer parameters; components are composed in `sandbox/main.cpp`.

## Step 1: get it building (done)

    nix develop
    cmake --preset debug && cmake --build --preset debug && ctest --preset debug
    ./build/debug/sandbox/sandbox    # expect a window with a dark clear color

Findings while getting here, worth knowing for later work:

- The git repo must use SHA-1 objects: nix (libgit2) and GitHub cannot read SHA-256 repos.
- nixpkgs has GCC 16 (`gcc16Stdenv`), glfw 3.4, glm 1.0, gtest 1.18 and Tracy 0.13 (ships a CMake package, so profiling is on). It has no flecs, Fruit or bgfx; see `nix/`.
- Fruit 3.7.1 needs `-DCMAKE_POLICY_VERSION_MINIMUM=3.5` under CMake 4 and installs no pkg-config/CMake files, so `EngineDependencies.cmake` finds it by hand (`Fruit::fruit`).
- Fruit component-function arguments must be hashable and comparable: pass pointers, not references.
- `Xlib.h` macros (`None`, `Bool`, ...) break Fruit headers. Code that includes `glfw3native.h` lives in its own translation unit (`platform/src/glfw_native.cpp`) and must never include Fruit.
- bgfx API 175 moved window handle, size and per-surface flags into `bgfx::SwapChain` (`Init::swapChain`, `bgfx::reset(flags, &swapChain)`); `Init::resolution` and `PlatformData::nwh/ndt` are gone. Most online examples still use the old API.
- `glfwCreateWindow` blocks until X reports the window visible (GLFW waits for VisibilityNotify). If the process spins in `waitForVisibilityNotify`, new windows are not being shown to that client (seen from the Claude Code session); hidden windows (`GLFW_VISIBLE` false, as the GPU tests use) are not affected.
- GPU access outside NixOS may need nixGL or the host driver path (`LD_LIBRARY_PATH` already includes `/run/opengl-driver/lib`).

## Step 2: roadmap, in the owner's agreed order

Text moved ahead of the ECS render system (owner, 2026-12-12): it carries the most risk (integer shader ops across backends) and the ECS draw list should be designed with both boxes and text known.

1. **2D box batcher with transparency.** *Implemented 2026-12-12; see "Step 2.1 notes" below.*
   - Submit quads via bgfx transient vertex buffers (or instancing); keep submission order where blending is on.
   - Use premultiplied alpha; one bgfx view per layer in sequential mode; sort by layer, z, material.
   - Material = shader program + blend state + uniforms; break batches only on material change.
   - Add shader compilation to CMake with bgfx.cmake's shaderc helpers, embedding binaries per backend.
2. **Slug text pipeline** (details below). *CPU and GPU sides implemented 2026-12-13.*
3. **ECS render system:** flecs components (`Transform2D`, `Sprite`/`Box`, `Text`) feed a system that builds a sorted draw list each frame. Rendering stays decoupled from the ECS. *First version implemented 2026-12-13; see "Step 2.3 notes (ECS)" below.*
4. **Images:** textured quads next to boxes and text (owner, 2026-12-13). *Implemented 2026-12-13; see "Images notes" below.*
5. **UI building blocks**, proposed 2026-12-13 and agreed by the owner, in this order:
   1. *Layout:* text measurement, plus automatic sizing and placement (rows, columns, padding, alignment), so UI is no longer positioned by hand. *First version implemented 2026-12-13; see "Layout notes" below.*
   2. *Keyboard input and focus:* key and character events from GLFW, a focused entity, the basis for text fields. *Implemented 2026-12-13; see "Keyboard and focus notes" below.*
   3. *Scrolling and clipping:* containers whose content is larger than they are (scissor or stencil per container). *Implemented 2026-12-13; see "Scrolling notes" below.*
   Also done along the way (2026-12-13): image atlases with removal, an image cache with ref-counted handles and asset paths in the ECS, single- and multi-line text fields, a font cache with on-demand glyphs.
6. **Next candidates**, proposed 2026-12-13 and added to the roadmap by the owner; order not decided yet:
   1. *Scrolling polish:* ~~draggable scrollbars, smooth (eased) scrolling, Shift+wheel for horizontal scrolling, PageUp/PageDown and arrow keys for a focused scroll container, auto-scroll while dragging~~ (done 2026-12-13, see "Scrolling notes"); still open: kinetic (fling) scrolling for touch, key repeat acceleration.
   2. *Layout extras:* ~~min/max sizes together with shrinking~~ (done 2026-12-13, see "Layout notes"), then wrapping (rows that break into lines; text wrapping inside layout needs width-constrained measuring, i.e. two passes per axis), text alignment inside a wider rect, overlay/absolute children, re-layout only when something changed (dirty flags, cached text metrics).
   3. *Text quality:* HarfBuzz shaping and kerning (pairs with FreeType; needed for ligatures and complex scripts) together with a shaped-run cache (key: font + string, em units, ref-counted), hit areas for text.
   4. *Fonts:* ~~fonts by path in the ECS~~ (done 2026-12-13), fallback chains (a second font for characters the first lacks), partial texture updates instead of re-uploading the whole font when it grows, a GPU test of the re-upload path.
   5. *Draw-call reduction, if measurements on realistic screens call for it:* first a shared shader for boxes and atlas images (boxes sample a white atlas region with their color as tint; about an hour), then overlap-aware reordering that groups non-overlapping quads by shader (real work, much bigger effect). See the reasoning in "Images notes".
   6. *Input polish:* ~~event-based pointer input (no missed sub-frame clicks)~~ (done 2026-12-13), events bubbling to ancestors, Escape to clear focus, global shortcuts; text field extras (undo/redo, Shift+click, length limits, password fields, IME, macOS Cmd shortcuts).
7. **Web validation (2026-12-13, owner's 3-step plan):** *done; see "Web notes" below.* Next for the web: test on a real browser GPU, especially mobile (medium precision).
   - *CI (2026-12-13, owner chose GitHub-hosted Actions with caching; the repo is private, so runs use the account's minutes):* `.github/workflows/ci.yml`: job `native` = `nix build` (tests included); job `web` (after `native`, sharing its nix cache) = web build + `tools/web-smoke-test.sh` (headless Chromium/SwiftShader; fails without the bgfx start line or on uncaught errors; screenshot uploaded). Caches: nix store via `nix-community/cache-nix-action@v7` (GC roots from `nix develop --profile` keep build dependencies), Emscripten's `build/em-cache` and ccache (`CMAKE_*_COMPILER_LAUNCHER`) via `actions/cache@v6`. Action versions as of 2026-12-13: checkout v7, nix-quick-install v36, cache-nix-action v7, cache v6, upload-artifact v7. No GPU tests in CI (no GPU on hosted runners). Fix 2026-12-13: the first two runs cached nothing (each took 40-55 min) because cache-nix-action purges before saving and the default token lacked `actions: write` ("Resource not accessible by integration", logged only as a warning in the post step); the workflow now sets `permissions: contents: read, actions: write`. Only the native job saves the nix store; the web job restores it with `save: false` (Emscripten/Chromium come from cache.nixos.org), keeping one ~GB-sized store within GitHub's 10 GB limit. Check `gh cache list` after a run to confirm a `nix-native-Linux-*` entry exists.
8. **Platform expansion:** macOS (needs Objective-C++ for the NSWindow handle), native Wayland (needs a `wl_egl_window` for bgfx), Windows, ARM, Emscripten/WebGL2. Add native CI runners for Mac and Windows; nix handles Linux. Tracy likely needs to be compiled out on the web.

### HiDPI notes (2026-12-13)

- Everything outside the renderer is in **logical pixels** (positions, sizes, text sizes, clips, pointer, layout, `WindowConfig`). `IWindow::contentScale()` = physical per logical pixel (GLFW content scale; the browser's `devicePixelRatio`; `ENGINE_CONTENT_SCALE` overrides). GLFW windows are created with `GLFW_SCALE_TO_MONITOR`. Pointer: cursor x (framebuffer / window size) / content scale, which is right on macOS, X11/Windows and in browsers.
- `IRenderer::beginFrame(size, contentScale)` (physical framebuffer + scale; <= 0 means 1), `IRenderer::contentScale()`. The projection spans framebuffer / scale; scissors go through `physicalScissor()` (`clip_rect.hpp`, tested); text dilation uses `minScale(transform) * scale` so it stays 1 physical pixel. Layout snaps positions to physical pixels (`round(v * s) / s`, tested at 1.5); the text field caret too.
- Web: in HiDPI mode Emscripten's GLFW sets the canvas CSS size itself, so the per-frame resize follows `window.innerWidth/innerHeight`.
- Verified: headless Chromium at device scale 2 renders 2560x1440 with the same logical layout and sharp text; pointer hover lands on the right control. Not verified: a real HiDPI desktop monitor (none here); `ENGINE_CONTENT_SCALE=2` exercises the path on a 1x screen.
- Images are not resolution-aware yet (no @2x assets); they are drawn scaled from their atlas texels.

### Web notes (2026-12-13)

- **Step 1, GLES on the desktop:** bgfx can contain desktop GL or GLES, not both. `nix/bgfx.nix` has a `gles` option (package `bgfx-gles`: only `BGFX_CONFIG_RENDERER_OPENGLES=30`, through EGL on Linux); `nix develop .#gles` + the `gles` preset build the engine against it and run the GPU tests with `ENGINE_GPU_TEST_BACKENDS=gles`. Result on the GTX 1070: all GPU tests pass on "OpenGL ES 3.0" with the same errors as GL/Vulkan. Caveat: removing the shader's `precision highp` changed nothing there (NVIDIA runs mediump at full precision), so the precision request is still unverified on hardware that honours mediump (mobile, some integrated GPUs).
- **Step 2, Emscripten build:** `nix develop .#web` (Emscripten 6.0.9, clang 22) + the `web` preset. `cmake/EngineWebDependencies.cmake` builds bgfx/bx/bimg (bgfx.cmake, GLES 3.0), flecs, Fruit and FreeType from the pinned sources with the native target names; glm is header-only, GLFW is Emscripten's JS port (`-sUSE_GLFW=3`), Tracy and tests are off, exceptions on (`-fexceptions`), C++ module scanning off (no `clang-scan-deps`). Shaders are compiled by the native `shaderc` (`ENGINE_SHADERC`). Engine changes: the canvas selector `#canvas` as native handle, `inside` always true (the JS port does not track hovering), `Application::run` uses `emscripten_set_main_loop_arg` (does not return; `runFrame()` is the loop body), sandbox preloads assets at `/assets`, custom page `sandbox/web/shell.html` (Emscripten's default page locks the pointer on click), `pre.js` logs uncaught stacks, `--profiling-funcs` keeps names. Output: ~3.7 MB wasm + 1 MB data.
- Problems found and fixed: libc++ lacks transitive includes libstdc++ has (Fruit's `wrappers.h` needs `<type_traits>`: force-included for Fruit users in the web build); Fruit 3.7.1's `NormalizedComponentStorageHolder` had no move constructor, which clang 22 rejects (`nix/fruit-holder-move.patch`, applied to the pinned source for native and web); `bgfx/embedded_shader.h` needs `bgfx::bx` linked explicitly; libc++ `std::ifstream` trapped in WebAssembly ("null function" in `basic_filebuf`, inside exception handling) so `loadImage` reads with C stdio.
- Input on the web (fixed 2026-12-13, reported by the owner): browsers deliver events between frames and `glfwPollEvents()` does nothing there, so clearing the event buffers before polling dropped all keyboard and wheel input (clicks worked: button state is polled). GLFW callbacks now fill pending buffers that `pollEvents()` hands over after polling, on all platforms. The canvas fills the window (`shell.html` CSS) and `pollEvents()` resizes the GLFW window to the canvas's CSS size each frame (HiDPI since 2026-12-13, see "HiDPI notes").
- Clipboard on the web (2026-12-13, owner: Ctrl+V did not work): Emscripten's GLFW clipboard only knows text copied inside the page, and browsers forbid synchronous clipboard reads. A JS `paste` listener (EM_JS in `glfw_window.cpp`) feeds the pasted text in as `TextEvent`s (CRLF/CR normalized), `clipboardText()` returns empty on the web so Ctrl+V does not also paste stale text, and `setClipboardText` also calls `navigator.clipboard.writeText`. Verified headless: a synthetic paste after Tab lands in the "Name" field. `tools/serve-web.sh [port] [--no-build]` builds and serves the web sandbox.
- Stack size (2026-12-13): Emscripten's default 64 KiB stack overflowed once the sandbox's `main` grew (release builds showed it as a "memory access out of bounds" in `malloc` while decoding a PNG; `-sSAFE_HEAP=1 -sASSERTIONS=2 -sSTACK_OVERFLOW_CHECK=2` at link time named it). `engine_core` now adds `-sSTACK_SIZE=1MB` to every web program.
- Testing input in headless Chromium: with `--virtual-time-budget` the page renders no frames between synthetic DOM events, so frame-polled input (clicks, drags) never registers there. Drive Chromium in real time over the DevTools protocol instead (`--remote-debugging-port`, `Input.dispatchMouseEvent`, `Page.captureScreenshot`; Node's built-in WebSocket is enough). Note: the nix stdenv exports `SIZE=size`, so do not use `SIZE` as a script variable inside `nix develop`.
- **Step 3, browser:** headless Chromium 159 with SwiftShader (software WebGL2) runs the sandbox: bgfx reports "OpenGL ES 3.0" and the frame matches the desktop (Slug text incl. on-demand glyphs, rotated text, atlas images, placeholder, layout panel, text fields, scroll list, ECS card). Interaction in a real browser and real GPUs still to be checked by the owner.

### Step 2.1 notes (box batcher)

- API: `engine::Box` (`render/box.hpp`): center, size, rotation (clockwise on screen), straight-alpha color, `layer` (uint8), `z`, `MaterialId`. Submit with `IRenderer::drawBox()` between `beginFrame()`/`endFrame()`; `Application::run(onFrame)` takes a per-frame callback for that.
- `BoxBatcher` (`engine_render_batching`, no bgfx, unit-tested) stable-sorts by (layer, z, material), premultiplies and packs colors, emits 4 vertices per box, and breaks batches on layer or material change or at 16384 quads (16-bit indices).
- bgfx backend: view 0 clears, layer N draws into view 1 + N in `ViewMode::Sequential`, pixel-space ortho projection (origin top-left, y down), transient buffers per batch, blend `ONE, INV_SRC_ALPHA`. Materials are a table of program + state indexed by `MaterialId`; only the built-in solid-color material (0) exists, and uniforms are not wired yet.
- Shaders live in `render/shaders/`, compiled by `bgfx_compile_shaders(... AS_HEADERS)` to SPIR-V, GLSL 430 and ESSL 300, and embedded with `BGFX_EMBEDDED_SHADER`. `bgfx_renderer.cpp` sets `BGFX_PLATFORM_SUPPORTS_DXBC/WGSL` to 0 because `embedded_shader.h` otherwise expects those on Linux.
- Verified: tests pass and the sandbox demo runs on the Vulkan backend. The OpenGL backend has not been exercised.

### Step 2.3 notes (ECS)

- `engine_ecs` (static lib, depends on the render API; the renderer does not know the ECS). Components in `ecs/components.hpp`: `Transform2D` (local to the `ChildOf` parent: position, rotation, scale), `WorldTransform2D` (computed `glm::mat3`), `DrawOrder` (layer, z), `BoxVisual` (centered on the origin), `TextVisual` (pen start at the origin), `Hidden` (tag, hides the subtree).
- `ecs/scene.hpp`: `registerSceneComponents`, `updateWorldTransforms(root)`, `submitDrawables(root, renderer)`, `renderScene(root, renderer)`. One depth-first pass from a root entity: world = parent * local; entities without `Transform2D` pass the parent transform through. Draw order is scene order (parents first, siblings in creation order) refined by `DrawOrder` through the renderer's stable (layer, z) sort.
- Sibling order relies on flecs `OrderedChildren`, which `registerSceneComponents` attaches to every entity with `Transform2D` (`With` trait). Without it flecs groups children by table (tested).
- Plain recursion, not flecs systems or cascade queries: cascade sorts by depth only, which would draw a later sibling's subtree under an earlier one's grandchildren. Revisit (cached queries, dirty flags) if scenes get large.
- Sandbox: an "ECS card" (layer 2) with a header, title and three badges with labels sways and pulses via the card's `Transform2D`.
- Interaction (2026-12-13, `ecs/interaction.hpp`): `BoxVisual::pivot` (fraction of the size placed on the origin; default center). `Interactive` tag makes a box pickable; `pick(root, point)` returns the topmost one in draw order (layer, z, scene order) using the inverse world transform, so rotated/scaled boxes hit where drawn. `PointerInteraction::update(root, window.pointer())` maintains `Hovered`/`Pressed` tags and emits a flecs `Click` event (press and release on the same entity) — subscribe with `entity.observe<Click>(...)`. `IWindow::pointer()` gives cursor position in framebuffer pixels (HiDPI-scaled), primary button, inside flag.
- Pointer buttons are event-based (2026-12-13): the GLFW button callback records every primary-button change with the cursor position (`PointerState::buttonEvents`, plus `pressPosition` for the last press). `PointerInteraction::update` replays them in order (`press(root, at)` / `release(root, at)`: pick at the event position, click when the release picks the pressed entity, a drag moves to the release point before ending); `ScrollInteraction` does the same for scrollbar presses. `buttonTransitions(state, wasDown)` returns the events, or for hand-built states the change inferred from `primaryDown`, so tests and callers without events behave as before. Pointer motion is still sampled once per frame (hover and drags use the end-of-poll position). Tests: tap within a frame, two clicks in one frame, release acting where it happened, a drag within one frame, a track tap, a text field tap. Verified in Chromium: two taps sent back to back without a frame in between are lost before the change and click twice after.
- Sandbox: the ECS card's badges highlight on hover, darken while pressed, and count clicks.
- Not yet: hit areas for text, keyboard focus, layout (sizes from content), text measurement/alignment in the ECS.
- Running the sandbox from the Claude Code session blocks in GLFW's `waitForVisibilityNotify` even when it runs fine for the owner; verification there relies on the GPU tests (hidden window).

### Dragging notes (2026-12-13)

- `Draggable{target, horizontal, vertical, min, max, threshold}` (`ecs/interaction.hpp`, adds `Interactive`): handled inside `PointerInteraction::update`, which already owns press/release. At the press it records the grabbed point in the target's local space (inverse of parent world x local, the owner's suggestion); each held frame it solves `parentNow * (position + R*S * grab) = pointer` with the parent's current world matrix (nearest ancestor with `WorldTransform2D`) and the target's current rotation/scale, so the grabbed point stays under the pointer even while parent or target animate (tested); locked axes keep the start value, the result is clamped, written to `Transform2D`, and `updateWorldTransforms(target, parentWorld)` (new subtree overload in `scene.hpp`) refreshes the subtree so drawing does not lag a frame. A drag past the threshold suppresses the release's `Click`. Events `DragStart`/`DragMove`/`DragEnd` on the handle, `Dragging` tag on the handle, `PointerInteraction::dragging()`. Deleting the target or removing `Draggable` mid-drag ends it.
- Fast drags (2026-12-13, reported by the owner: a quick press-and-move did not start the drag): the pointer is polled once per frame, so the press was picked where the cursor already was, off the handle (sometimes on another control, which then clicked). The GLFW mouse-button callback now records the cursor position at the press (`PointerState::pressPosition`, `pressPoint()`); `PointerInteraction` picks the press target there and measures the drag from it, text fields place the caret there. Verified in Chromium over CDP with press and move sent before the next frame (failed before, works after).
- Laid-out children cannot be dragged (layout rewrites their position); layout roots and non-`LayoutItem` children can.
- Tests: `tests/drag_test.cpp` (follow, threshold/click, handle -> target, axes/limits, rotated+scaled parent, deletion/removal) and the guide recipe in `docs_examples_test.cpp`.
- Sandbox: the layout panel moves by its header; a "Volume" slider (knob on a track, horizontal, clamped); the ECS card moves by its blue header while it keeps swaying (the loop now animates only its rotation and scale); the scroll list frame is itself `Draggable` (title and padding drag it, rows keep their presses).
- Not yet: drag and drop (drop targets, hover-while-dragging), keyboard nudging, inertia, snapping to a grid, auto-scroll of a scroll container while dragging inside it.

### Keyboard and focus notes

- Platform (`platform/input.hpp`): `IWindow::inputEvents()` returns the `InputEvent`s (`KeyEvent{Key, KeyAction press/repeat/release, KeyModifiers}` or `TextEvent{codepoint}`) collected by GLFW key/char callbacks during the last `pollEvents()`. `Key` is engine-owned (mapping in `platform/src/glfw_keys.cpp`, tested). Text entry must use `TextEvent` (layout and dead keys applied), never key codes.
- ECS (`ecs/focus.hpp`): `Focusable` tag; `FocusManager::update(root, events, &pointerInteraction)` maintains the `Focused` tag. Tab / Shift+Tab cycle visible focusables in scene order (wrapping); a press on a focusable focuses it, a press elsewhere clears focus; deleted or hidden entities lose focus. Emits flecs events on entities: `FocusGained`, `FocusLost`, `KeyInput{KeyEvent}` (Tab is consumed), `TextInput{codepoint}`. Enter/Space presses on a focused `Interactive` entity emit `Click` (keyboard activation) unless it has `AcceptsText`.
- `PointerInteraction` now exposes `pressedThisFrame()`/`pressTarget()` for focus-on-click.
- `appendUtf8` / `popBackUtf8` (text module) for editing UTF-8 strings.
- Sandbox: panel buttons and the close button are focusable (accent focus ring, Enter/Space click them); a "Name" field accepts typing with a blinking caret and Backspace.
- Not yet: IME composition, events bubbling to ancestors / a handled flag, keyboard shortcuts outside focus, Escape to clear focus.

### Scrolling notes (2026-12-13)

- `PointerState::wheel`: wheel/touchpad delta of the last poll (GLFW scroll callback), in steps; y > 0 scrolls up.
- `ScrollContainer` (`ecs/scroll.hpp`) on a `LayoutContainer` with a fixed or grow size: `vertical` (default) / `horizontal`, `wheelStep`, scrollbar options; `offset`, `content`, `viewport` maintained by layout. `updateLayout` records content (measured, padding included) and viewport, clamps the offset and shifts children by the rounded offset.
- Clipping: `submitDrawables` passes a clip down the tree; a scroll container clips its subtree to its rectangle (screen-space bounds via `transformedBounds` in `affine2d.hpp`), nested containers intersect, text fields intersect their own clip with the inherited one, and fully clipped subtrees are skipped. `pick` applies the same clips, so scrolled-out items cannot be hit.
- Scrollbars: a 4 px thumb (`scrollbarThumb`) drawn above the content when it overflows. Not draggable yet.
- `visibleClip(entity)`: the clip the scene pass applies to an entity, for overlays drawn outside it (the sandbox focus ring used none and escaped scroll lists).
- `ScrollInteraction::update(root, pointer, focused)`, called before layout: the wheel scrolls the innermost container under the pointer that can still move that way, otherwise the next outer one (chaining); a plain wheel scrolls horizontal-only containers sideways. When focus changes, every scroll container around the focused entity scrolls just enough to show it (far edge in, never pushing the near edge out).
- Tests: content/viewport/offset and clamping, wheel scrolling and chaining, clipping and nested clip intersection, picking through clips, scroll-into-view on focus, scrollbar thumb geometry; mutations of clip propagation and chaining are caught.
- Sandbox: "Scroll list" with 30 focusable rows at the bottom left.
- **Polish (2026-12-13):** `ScrollInteraction::update(root, pointer, focused, events, seconds)`.
  - Scrollbars: an OnAdd observer gives every `ScrollContainer` two `ScrollbarTrack` children (invisible 12 px `Interactive` strips, layer of the container, z + 1000, `Hidden` when nothing scrolls), placed by layout (`detail::placeScrollbarTracks`; the scroll block in `arrange` now runs before the empty-items return). Real entities so picking gives them the press (rows below are not clicked) and `Hovered` drives the wider (8 px) thumb. `ScrollInteraction` handles the press itself, before layout, so the content follows the thumb in the same frame; a track press beside the thumb pages (7/8 viewport). `FocusManager` ignores presses on tracks. Removing `ScrollContainer` deletes the tracks (OnRemove).
  - Smooth: `target`/`animating`; exponential easing at 18/s from `seconds`; without `seconds` (NaN default) everything jumps, which keeps older callers and tests unchanged. Setting `offset` directly still jumps. Thumb drag and auto-scroll are never smoothed.
  - Keys: arrows / PageUp / PageDown / Home / End, innermost container around the focused entity (else under the pointer) that can move; skipped while an `AcceptsText` entity has focus.
  - Shift+wheel: the GLFW scroll callback turns a pure-vertical delta into x while Shift is down (browsers/macOS that already send x are left alone).
  - Auto-scroll: press target `Dragging` or a drag-selecting `TextField`; speed 12 px/s per px past a line 16 px inside the edge (capped at 100 px).
  - Boxes with alpha 0 are no longer submitted (the tracks are such boxes).
  - Tests: 10 in `ScrollInteractionTest` (tracks, thumb drag without row clicks, paging, focus kept, hover width, keys incl. text focus, keys without focus, easing, auto-scroll, removal); mutations of the focus guard and the thumb mapping are caught. Verified in Chromium in real time (thumb drag, wheel, click-to-focus + PageDown/End/Home).
- Not yet: kinetic (fling) scrolling, exact clipping of rotated containers (they clip to their screen bounding box), auto-scroll for text fields' own internal scrolling beyond what caret-follow gives.

### Text field notes (2026-12-13)

- Clipping primitive: `Box`, `Text`, `Image` take an optional `clip` (`ClipRect`, window pixels, `render/clip_rect.hpp`); the renderer applies it as a bgfx scissor per batch and the `DrawList` breaks batches on clip changes. Rotated content is clipped to its screen-space bounding box. This is the start of the scrolling-and-clipping roadmap item.
- `TextEditor` (text module, pure, tested): single-line UTF-8 text with caret and anchor on code point boundaries; insert (replaces the selection; line breaks become spaces, control characters dropped), backspace/delete by code point or word, moves by code point or word with optional extend, home/end, select all, select word at. `caretX` / `offsetAtX` convert between byte offsets and pixels with the same advances as drawing.
- `IClipboard` (platform): UTF-8 clipboard; `GlfwWindow` implements it and `getWindowComponent()` binds `IWindow` and `IClipboard` to the same instance.
- `TextField` (ECS, `ecs/text_field.hpp`): font, size, placeholder, padding, colors, plus editing state. Adding it adds `Interactive`, `Focusable`, `AcceptsText` (flecs `With`). Must be laid out (`LayoutItem`); fit size = placeholder width and one line height plus padding, never the typed text (a field that grew with its text jittered: layout runs before input, so the scroll lagged a frame behind the width; regression test). Keys: arrows (Ctrl word, Shift select), Home/End, Backspace/Delete (Ctrl word), Ctrl+A/C/X/V, Enter (`TextSubmitted` event), Escape (collapse selection); every edit emits `TextChanged`. Mouse (in `updateTextFields`, after `FocusManager::update`): click places the caret, drag selects, double click selects a word. Caret blinks (solid right after activity); horizontal scroll keeps the caret visible; text, selection and caret are clipped between the horizontal paddings.
- flecs detail: `entity.emit<E>()` without component ids only reaches entity observers, so each text field gets its own `KeyInput`/`TextInput` observers when the component is added. Observers cannot be created on the deferred stage an observer callback receives; the code rebinds the entity to `world.get_world()` first (a segfault otherwise).
- Tests: `TextEditor` (UTF-8, words, selection, control characters), caret/x mapping, and `TextField` end to end with real focus, layout and a fake clipboard (typing, editing keys, clipboard, submit, unfocused input ignored, click/drag/double click, scrolling, fit size, clipped drawing, component removal and entity deletion).
- Sandbox: the layout panel has "Name" and "Note" fields, a 4-row multi-line "Notes" field and a status line showing the last submitted text.
- **Multi-line (2026-12-13):** `TextField{.multiline = true, .rows = N}`. `TextEditor` multiline mode keeps line breaks (`\r\n`/`\r` normalized to `\n`). `wrapLines` (text module, tested) splits at `\n`, wraps after the spaces before a word that would not fit, splits overlong words; `lineOf` maps an offset to its visual line (a soft-wrap boundary belongs to the next line). Single- and multi-line fields share one line model (single-line = one unwrapped line). Up/Down keep a goal column (reset after any other key, and when Up/Down jump to the text start/end at the first/last line); Home/End act on the visual line (End stops before the space a soft wrap broke after), Ctrl+Home/End on the whole text; Enter inserts a line break, Ctrl+Enter submits. The field re-wraps at its inner width every update and caches font data and wrap width so key observers can re-wrap after edits in the same frame. Vertical scroll keeps the caret line visible; text is clipped inside all paddings; selection is drawn per line (with a small extension where it continues past a line end). Fit height = `rows` x line height (ascender - descender + line gap) + padding, independent of the content.
- **Scrollbar and width (2026-12-13, owner request):** multi-line fields draw a thumb in the right padding when the text overflows (`textFieldScrollbarThumb`; 4 px, 6 px while hovered/dragged); the 12 px strip takes presses (drag the thumb, page beside it) instead of placing the caret; the wheel over the field scrolls 3 lines, and `ScrollInteraction` leaves the wheel to a field that can still scroll (`textFieldCanScroll`). Caret-follow now runs only after edits/caret moves/re-wraps (`revealCaret`, set by `touch`), otherwise wheel and bar scrolling would snap back. `scrollRange` is maintained per update. The sandbox "Notes" field was ~10 px wider than its row because the fit width came from its long placeholder and items never shrink: multi-line fit width is now capped at 12 em and the placeholder wraps. Tests: 6 (no bar when it fits, thumb geometry, wheel without snap-back then typing reveals, thumb drag without caret move, paging, capped width + wrapped placeholder). Verified in Chromium.
- Not yet: undo/redo, Shift+click to extend (the pointer state has no modifiers), maximum length / input filters, password masking, IME composition, macOS Cmd shortcuts, mouse-wheel scrolling, PageUp/PageDown, a caret affinity for soft-wrap boundaries (End on a line split inside a word shows the caret at the next line start).

### Layout notes

- `ecs/layout.hpp` (`engine_ecs`): flexbox-like. `LayoutContainer` (direction row/column, padding l/t/r/b, gap, align across: start/center/end/stretch, justify along: start/center/end/space-between) arranges the children that have a `LayoutItem` (per-axis `SizeRule`: `fit()` = content, `fixed(px)`, `grow(weight)` = content plus a weighted share of the leftover; across the direction a grow item fills). Other children keep their own transforms; `Hidden` items take no space.
- `updateLayout(root, available, renderer)`: measure bottom-up (text via `measureText` with fonts from the new `IRenderer::fontData`, images by `ImageVisual::size`, containers by children + gaps + padding), then arrange top-down. Writes `Transform2D::position` (top-left relative to the parent, rounded to whole pixels; rotation/scale kept) and `LayoutRect{size}`. A root without `LayoutItem` takes `available`; with one, `grow` axes take `available`. Call before `updateWorldTransforms()`.
- Entities with a `LayoutRect` draw boxes/images filling the rect from their origin (ignoring visual size and pivot), start text at the first baseline (ascender), and are hit-tested on the whole rect.
- `measureText` (text module) uses the same advances, newlines and .notdef fallback as `layoutText`, so measured and drawn text agree.
- Tests: padding/gap, fit containers, grow weights, align, justify, text and image sizing, nesting, pixel rounding, kept rotation, hidden items, drawing and picking of laid-out entities; mutations of grow weights and stretch are caught.
- Sandbox: a "Layout panel" (layer 3, right side) built only from layout rules; OK/Cancel append their click count to the label, and the footer reflows.
- **Min/max and shrinking (2026-12-13):** `LayoutItem{.minSize, .maxSize, .shrink}`; measure records minimum/maximum per entity and clamps the preferred size; `resolveMainAxis` does flexbox-style flexible lengths (grow by weight up to max, or shrink by `shrink x basis` down to min; items hitting a limit freeze and the rest is redistributed); across, stretch is clamped to min/max and items wider than the container are narrowed to it (down to min; CSS does not do this, but it is what makes nested rows fit). Automatic minimums: text/images = content, text fields = 1 em + padding wide and fit height, containers = items' minimums + gaps + padding (padding only along a scrolling axis), boxes 0, `fixed` = its value unless `minSize` is given. `LayoutRect::contentMin` exposes the automatic minimum. Tests: 9 (proportional shrink, freeze at min, shrink 0, fixed/text keep size, text field in a row incl. contentMin, max caps grow and passes the rest on, min/max on fit and stretch, narrowing across with nested shrink, scroll container shrinks and scrolls); mutations of the min clamp and the narrowing are caught. Sandbox: a resize grip at the panel's bottom-right (clamped to `contentMin`); the Volume track has `minSize` 60 and the knob keeps its value as the track resizes.
- Not yet: wrapping (rows that break into lines), text alignment inside a wider rect, absolute/overlay children inside a container, percentage sizes, re-layout only when something changed (it runs fully every call).

### Images notes

- CPU (`engine_image`, `render/image_data.hpp`): `ImageData` is RGBA8, premultiplied alpha, with a full mip chain (2x2 box filter in premultiplied space). `decodeImage`/`loadImage` use bimg (`bgfx::bimg_decode`, part of the bgfx package: PNG, JPEG, TGA, BMP, ...); `makeImage` builds one from straight-alpha pixels in code.
- Renderer: `IRenderer::addImage(ImageData)` uploads the image (atlas page or own RGBA8 texture with mips, linear filtering, clamp) and returns an `ImageId`; `drawImage(Image)` places it like a `Box` (center, size, rotation, transform, layer, z) plus `uv` source rect and straight-alpha `tint`. Third quad kind in `DrawList`; one material per image texture (`0x8000 + texture index`, fonts use `1 + id`). Shaders `vs_image.sc`/`fs_image.sc`: texture times premultiplied tint.
- ECS: `ImageVisual` (image handle, size, tint, pivot, uv); `Interactive` entities without a `BoxVisual` are hit by their image rectangle.
- **Image cache (2026-12-13, `engine/assets`, `engine_assets`):** Fruit service `IImageCache` (`getImageCacheComponent`, needs `IRenderer` and an `AssetConfig{root}` from the composition root). `load(path)` resolves against the root, normalizes the path and shares one upload per file; `add(ImageData)` uploads generated images uncached. Both return `ImageHandle`: copyable, reference-counted, carries id and pixel size; the last copy calls `IRenderer::removeImage`. `ImageVisual` holds a handle, so destroying an entity or replacing its component releases the image (flecs runs the destructor; tested). Handles released after the cache is gone no longer call the renderer. Single-threaded.
- Missing or unreadable files (2026-12-13): `load()` logs an error and returns a shared 16x16 magenta/black checkerboard placeholder (`ImageHandle::isMissing()`). The same happens when the renderer rejects an upload (`addImage` throws for images larger than the GPU's `maxTextureSize` or when ids/textures run out), for `load()` and `add()` alike; nothing throws out of the cache (which matters because flecs observers call it) unless the placeholder itself cannot be uploaded. The atlas cannot run out of slots: it opens a new page, and images over 512 px get their own texture. Failures are not cached, so a file that appears later loads on the next `load()`.
- Paths in the ECS: `ImageVisual{.path = "images/x.png"}` is resolved by a flecs OnSet observer through the cache registered with `registerImageAssets(world, cache)` (stored as a world singleton; the composition root passes the Fruit-provided cache). Same path shares one image; setting a new path releases the old one; a zero `size` becomes the image's pixel size. Path and handle live in one component on purpose: a separate source component would race with later `set<ImageVisual>` calls that reset the handle.
- Tests: PNG decode against known pixels, mip averaging, draw-list vertices, scene/pick; GPU test draws an image 1:1 and checks every channel (max error 1 on Vulkan and OpenGL).
- Assets: `assets/images/*.png` are generated by `tools/make_test_images.py` (standard library only).
- **Atlas and batching (2026-12-13):** images up to 512 px go into shared 2048x2048 RGBA8 atlas pages (`render/src/bgfx_image_atlas.*`); larger ones keep their own texture. The material is the texture (page), so all images on a page draw in one batch; `drawImage` remaps the image-relative `uv` into the page. Packing: `AtlasPacker` (guillotine tree, best area fit, cut that keeps the larger leftover piece, 8-texel cells; `render/atlas_packer.hpp`, CPU, tested). Replaced the first skyline packer to support removal: freeing a slot merges sibling leaves upwards, so freeing everything restores the whole page (tested). Each image is padded by `padImage` with an 8-texel edge-repeating gutter and grown to a multiple of 8, then all its mip levels are uploaded into the slot: filtering and mip levels 0-3 never mix neighbours; below 1/16 scale slight bleeding is possible. Atlas pages must be created without data (bgfx makes textures created with data immutable) and are cleared level by level.
- Removal (2026-12-13): `IRenderer::removeImage(id)`. `ImageId` is 32 bits: slot index + generation (`core/slot_map.hpp`, tested), so stale ids are rejected instead of drawing whatever reuses the slot. The release (atlas slot cleared to transparent and freed, or a large image's texture destroyed and its material index recycled) is deferred until after `bgfx::frame()`, so removing an image already queued this frame is safe. Empty atlas pages are not destroyed.
- Limits: `uv` outside [0, 1] (tiling/repeat) is not supported for atlased images. No defragmentation: a page that becomes fragmented stays so until slots merge back.
- Sandbox: the dot grid replaces one dot every 8 frames with a new random-size one (12-60 px), so atlas slots are freed and reused continuously; visible with `ENGINE_DEBUG_ATLAS=1`.
- `IRenderer::debugDrawAtlasPage(page, topLeft, size, layer)` draws a whole page; the sandbox shows page 0 on a checkerboard with `ENGINE_DEBUG_ATLAS=1`.
- Boxes and images do not batch together (different shaders: flat color vs. texture). A shared shader would merge them (boxes sample a white atlas region, colour as tint), cutting a box/icon/label row from about 3 draw calls to 2; text still needs its own shader. Not urgent: a few hundred draw calls are cheap on desktop, and it ties boxes to atlas page 0. The bigger lever, if ever needed, is overlap-aware reordering (group non-overlapping quads by shader), which can bring a 100-row list to about 3 draw calls. Decide after measuring a realistic screen with `IRenderer::stats()`.
- `IRenderer::stats()` reports draw calls, quads and atlas pages of the last frame; the sandbox prints them under a grid of 64 generated icons, which should cost a single draw call.
- GPU test: two atlased images in one batch are pixel-exact at 1:1, and an 8x enlarged white image next to a black one stays white (fails without the gutter: darkest 121).
- Not yet: sRGB-correct filtering/blending (everything blends in gamma space, like boxes and text), nine-slice scaling.

### Slug text notes

- Lengyel dedicated the Slug patent to the public domain in March 2026 and published reference shaders at https://github.com/EricLengyel/Slug (checked at commit e8c5f6d, 2026-12-07). License: MIT or Apache-2.0 (the pixel shader file says MIT); the README adds that distributed software using the code must give credit. Copy kept in `licenses/Slug-LICENSE-MIT.txt`; credit line: "Slug shader code Copyright 2017 by Eric Lengyel."
- No glyph atlas: each glyph is a quad; the pixel shader computes coverage from quadratic Bezier outlines.
- CPU builds two textures per font: a **curve texture** (4 x 16-bit float channels: x1, y1, x2, y2) and a **band texture** (lets each pixel test only nearby curves). Multiple fonts can share one texture pair; all text of a font batches together.
- **CPU side implemented 2026-12-12** in `engine/text` (`engine_text`, FreeType, no bgfx):
  - `FontFace` (pImpl, FreeType hidden): metrics and outlines in em space, y up, unhinted (`FT_LOAD_NO_SCALE`). CFF cubics become quadratics within 1/4096 em (`appendCubicAsQuadratics`).
  - `buildSlugFontData(face, codepoints)` packs both textures exactly as the reference shaders read them: curve texture RGBA16F, band texture RG16UI, both 4096 wide. Coordinates are rounded to half precision before band assignment and sorting. Each contour and each glyph's band block stays in one row, because the shaders read `x + 1` / `x + i` without wrapping. Band counts per direction: fewest bands (max 16) that reach the smallest maximum curves-per-band. Adjacent identical band lists are shared.
  - `SlugGlyph` carries what the vertex data needs: band location, band max, band transform, em bounds, advance.
  - `tests/slug_reference.hpp` is a line-for-line C++ port of the reference pixel shader; tests render glyphs from the packed textures with it (solid stem, empty counter, antialiased edge, TTF vs OTF agreement). Use it as the reference when porting the shader to bgfx.
  - Printable ASCII of Inter: 1 curve row (32 KiB) + 3 band rows (48 KiB).
- **GPU side implemented 2026-12-13:**
  - API: `IRenderer::addFont(shared_ptr<const SlugFontData>)` uploads the textures and returns a `FontId`; `IRenderer::drawText(Text)` takes UTF-8, a baseline pen position and a size in px per em. Text sorts with boxes by (layer, z); each font is its own material.
  - `layoutText` (text module) places glyph quads: advances, `\n`, .notdef fallback (always built as glyph 0), no kerning. Quads grow by 1 px (`kGlyphDilationPixels`) instead of the reference shader's Jacobian dilation, which is enough for unrotated 2D text. Rotated or scaled text would need the real dilation.
  - `DrawList` (replaced `BoxBatcher`) sorts boxes and glyphs together; batches break on kind, layer or material.
  - Shaders: `render/shaders/vs_text.sc`, `fs_text.sc` (port of the reference pixel shader). Per-glyph data travels as `flat` float varyings and is rounded to int. On ESSL the shader requests `highp` (shaderc defaults to mediump) and `highp usampler2D`.
  - `render/src/bgfx_quad_pipelines.*` holds programs, layouts, font texture upload (checks RGBA16F and RG16UI support) and submission, shared by the renderer and the GPU tests.
  - GPU tests (`tests/gpu/`, `ENGINE_BUILD_GPU_TESTS`, on in the debug preset, label `gpu`, off in nix builds): render text offscreen through the real pipeline, read it back, compare each pixel with `tests/slug_reference.hpp`. Vulkan and OpenGL 4.3 (GTX 1070, driver 580): max error 1-3 of 255, one pixel at 14. `ENGINE_BGFX_RENDERER=vulkan|opengl` selects the backend in the sandbox and the GPU tests.
  - Not verified yet: ESSL/WebGL2 on a real device (compiles only).
- **2D transforms (2026-12-13):** `Box` and `Text` carry `glm::mat3 transform` (`render/affine2d.hpp`: `affine2D`, `rotationAround`, `minScale`), applied on the CPU to quad corners after local placement; glyph em coordinates stay with their corners, so the unchanged shader renders transformed outlines. Text dilation uses the transform's smallest singular value so it stays at least 1 px on screen. fwidth()-based antialiasing gets up to ~1.4x softer at 45 degrees (same as the reference). GPU tests cover rotated and non-uniformly scaled text (max error 5-6, one pixel up to 36). This is the hook for the ECS: world transforms become these matrices.
- **On-demand glyphs and font cache (2026-12-13):**
  - `SlugFont` (text module): a growing font (FontFace + Slug data + persistent packer). `ensureGlyphs(text)` builds glyphs for code points not seen yet and appends them (existing texels never move); code points the font lacks map to .notdef once; control characters are skipped; `version()` increments on changes. Tested: incremental glyphs render exactly like a batch build, and earlier glyph headers are unchanged.
  - Renderer: `addFont(shared_ptr<SlugFont>)`, `font(id)`, `removeFont(id)` (textures released after the frame; ids not reused). `drawText` ensures glyphs before layout; fonts whose version changed get new textures at the start of `endFrame()`, old ones are destroyed after `bgfx::frame()`. The whole font is re-uploaded on growth (rare: once per new character).
  - ECS: layout ensures glyphs before measuring text and placeholders; text fields ensure glyphs for their text every update (so typed characters show at once).
  - `IFontCache` (assets, Fruit, `getFontCacheComponent`): `load(path)` shares one font per normalized path, starting with printable ASCII; `FontHandle` is reference-counted (last copy calls `removeFont`), `id()` is `kNoFont` when empty. Missing files log an error and return an empty handle (text with it is skipped).
  - Measured before deciding against a per-string text cache (2026-12-13, -O2, 20-25 character labels re-laid-out every frame): 100 labels 0.36 ms/frame, 1000 labels 4.2 ms; a perfect layout cache would save only 35-40% (vertices and sorting remain). There is no GPU resource per string with Slug. A shaped-run cache (key: font + string, stored in em units, ref-counted) becomes worthwhile with HarfBuzz.
  - Fonts in the ECS (2026-12-13): `TextVisual` and `TextField` have `fontPath` and a `FontHandle font` (no longer a `FontId`); OnSet observers resolve path -> handle through the cache registered with `registerFontAssets(world, cache, defaultFontPath)`, else keep a given handle, else use the world's default font (a singleton). Entities hold their fonts, so the last one releases a font. Missing fonts leave the handle empty (text skipped). Immediate-mode `Text`/`drawText` still take a `FontId`. Tests in `tests/font_assets_test.cpp`.
  - Not yet: font fallback chains (a second font for characters the first lacks), partial texture updates instead of full re-uploads, a GPU test of the re-upload path.
- Outlines: **FreeType** (decided by the owner 2026-12-12, for its wider format support: TTF and OTF/CFF). Decompose outlines with `FT_Outline_Decompose`; convert CFF cubics to quadratics. FreeType is in nixpkgs (`freetype`); add it to the flake when Step 2.3 starts. Shaping (HarfBuzz, which pairs with FreeType) comes later.
- The reference shaders are HLSL SM5 and use integer ops (`asuint`, bit shifts) and integer texture fetches. In bgfx these must work on every backend, so **treat WebGL2 as the web baseline (drop WebGL1)**, and check the pinned bgfx version's integer sampler support; use `#if BGFX_SHADER_LANGUAGE_*` branches where needed.
- For the orthographic 2D case, the reference's perspective-based dilation (inverse Jacobian) simplifies to scaling by pixel size.
- Output premultiplied-alpha coverage so text blends like boxes.
- Limits: no hinting (small text can look softer); outline glyphs only (no color emoji or bitmap fonts, which need a separate path).

## Out of scope for now

macOS, Windows and ARM builds; hinting; asset pipeline. (The web build exists since 2026-12-13; see "Web notes".)

Test fonts: `assets/fonts/Inter-Regular.ttf` (TrueType, quadratic) and `Inter-Regular.otf` (CFF, cubic), Inter 4.1, SIL OFL 1.1 (`assets/fonts/LICENSE.txt` must ship with them).
