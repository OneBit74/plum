# PLUM: handoff to Claude Code

Read this first. It covers what the project is, what exists, what has **not** been verified, and what to do next. Details of the API are in the user guide (`docs/GUIDE.md`), data structures and algorithms in `docs/ALGORITHMS.md`, history in git.

## Goal

A cross-platform **2D engine** named **PLUM** (Portable Layout & UI Machine; owner, 2026-12-18): namespace `plum::`, headers `<plum/...>`, targets `plum_*`, macros and environment variables `PLUM_*`. Primary rendering needs: text, boxes, custom shaders, transparency.

- One UI system for **both desktop applications and games** (owner, 2026-12-17): people should learn one tool, not two. Features one side needs go into the shared engine, not a fork (see roadmap item 3).
- Long-term targets: Linux, Windows, macOS, x86, ARM, WebGL (this is why bgfx was chosen).
- First target was Linux x86_64 with GCC 16; macOS (Apple Silicon) and the web build work too.

## Chosen stack (decided by the owner, do not swap without asking)

| Concern | Choice |
|---|---|
| Language | C++26 (GCC 16 on Linux, clang 22 on macOS and web) |
| Build / env | CMake (3.28+), nix flake |
| Rendering | bgfx (nix package built via bgfx.cmake, includes shaderc) |
| Windowing | GLFW 3.4 |
| Math | glm |
| ECS | flecs (v4 API) |
| Profiling | Tracy |
| Module composition | Google Fruit (dependency injection) |
| Tests | gtest / gmock |
| Text rendering | **Slug algorithm** (GPU Bezier-curve text), not an MSDF atlas; FreeType outlines, HarfBuzz shaping |
| Accessibility | AccessKit (`accesskit-c`, a Rust crate built from source by `nix/accesskit-c.nix`) |

Fruit, flecs, bgfx and accesskit-c are **not in nixpkgs**; `nix/` builds them from pinned flake inputs with the engine's stdenv. bgfx.cmake FetchContents bx/bimg/bgfx, which the nix sandbox forbids, so those three are separate flake inputs pinned to the commits the locked bgfx.cmake declares: bump all four together. Before bumping flecs, see "Event handlers and flecs".

## Current state (2026-12-18)

Builds warning-free (`-Wall -Wextra -Wpedantic -Wshadow -Werror`: every preset and `nix build` set `PLUM_WARNINGS_AS_ERRORS`; checked on macOS debug, release and web, 2026-12-18; GCC on Linux is checked by CI's `nix build`) and all tests pass (678 in the debug preset, GPU tests included) on NixOS x86_64 and macOS Apple Silicon (Metal); `nix build` runs the tests; the web build runs in Chromium (CI) and Chrome/Firefox on the Mac.

```
flake.nix              dev shells (default, gles, web), package, checks; pinned sources for bgfx/bx/bimg, Fruit, flecs, accesskit-c
nix/                   packages not in nixpkgs: fruit, flecs, bgfx (+ gles variant), accesskit-c
CMakePresets.json      presets: debug, release, gles, web (Ninja, build/<preset>)
cmake/                 PlumTargets (warnings, plum_target_defaults), PlumDependencies, FindFruit/FindAccessKit (no CMake packages upstream), PlumConfig.cmake.in (installed package), PlumWebDependencies + web-dependencies/ (web deps built into a prefix)
plum/core              profiling.hpp macros, State<T>, slot map; links glm + Fruit (+ Tracy), requires cxx_std_26
plum/settings          SettingsStore (settings kept between runs: file per user, localStorage on the web), persistent<T>
plum/platform          IWindow, IWindowSystem, IClipboard, input events; GLFW impl
plum/render            IRenderer, DrawList, damage, clip chains, atlas packer; bgfx impl
plum/text              FontFace (FreeType), SlugFont (on-demand glyphs), HarfBuzz shaping, bidi, text layout, TextEditor
plum/assets            IImageCache / IFontCache: cached loading, ref-counted handles
plum/accessibility     IAccessibility; AccessKit (macOS) and web adapters
plum/ecs               scene, layout, input, focus, text fields, scrolling, widgets (src/widgets/), modals, bindings, native windows, UiSystem
plum/app               Application main loop, depends on interfaces only
sandbox/               demo app: composition root and loop (main.cpp), one file per window
examples/              small complete programs (calculator/, clock/, plum/)
bench/                 ui_bench: per-phase frame timings of an app screen (release build, needs a GPU)
docs/                  GUIDE.md, ALGORITHMS.md, design/, examples/ (guide recipes and pictures)
tools/                 browser smoke/interaction tests, profile.sh, serve-web.sh, test asset generators
tests/                 unit tests (mocks, no GPU), gpu/ (real renderer, hidden windows), web/ (Node), package/ (a project using the installed package)
```

Architecture decisions to preserve:

- **Fruit for services, not entities.** Window, renderer, caches, accessibility are Fruit components; per-entity data lives in flecs. Constructors use `INJECT(Class(Dep* dep))` with pointer parameters; components are composed in the app's `main.cpp`.
- **Interface/impl split.** Each module has an `*_api` INTERFACE target and an impl target with the third-party dependency. Tests link only the api targets, so they need no GPU or window.
- **C++26 is requested per target** through `plum_core`, never via a global `CMAKE_CXX_STANDARD`, so bgfx keeps its own standard.
- **Profiling goes through `PLUM_*` macros** (`core/profiling.hpp`); they compile to nothing without Tracy (web build).
- **Everything outside the renderer is in logical pixels**; `IWindow::contentScale()` converts.
- **The app decides** (owner's principle): modals do not close on Escape/outside clicks unless flagged, tab bars only *request* closing, etc.

## Building and environment

    mkdir -p .nix-profiles && nix develop --profile .nix-profiles/dev
    cmake --preset debug && cmake --build --preset debug && ctest --preset debug
    ./build/debug/sandbox/sandbox

Other shells: `nix develop .#web` + preset `web` (Emscripten), `nix develop .#gles` + preset `gles` (Linux only, bgfx built for GLES through EGL). `tools/serve-web.sh` builds and serves the web sandbox.

Pitfalls found so far:

- Use `nix develop --profile`: a plain shell is no GC root, and Determinate Nix's automatic GC deleted its packages mid-build. `nix develop <profile>` reuses the saved environment: after the flake's shell changes (e.g. the PLUM rename of the `ENGINE_*` variables) refresh it with `nix develop .#<shell> --profile <profile>`.
- The git repo must use SHA-1 objects (nix/libgit2 and GitHub cannot read SHA-256 repos).
- Fruit 3.7.1: needs `-DCMAKE_POLICY_VERSION_MINIMUM=3.5` under CMake 4, ships no CMake/pkg-config files (found by hand), needs `-include type_traits` with libc++, and a patch for a missing move constructor (`nix/fruit-holder-move.patch`). Fruit component-function arguments must be hashable: pass pointers.
- `Xlib.h` macros break Fruit headers: code including `glfw3native.h` lives in `platform/src/glfw_native.cpp` and never includes Fruit.
- bgfx API 175 moved window handle, size and per-surface flags into `bgfx::SwapChain`; most online examples use the old API. bgfx presents a frame at the start of the *next* `bgfx::frame()` unless `BGFX_RESET_FLIP_AFTER_RENDER` is set (the renderer sets it; without it kept frames showed the previous state). Textures created with data are immutable: create updatable ones (atlas, fonts, clip table) without data.
- macOS: clang 22 for everything (GCC cannot parse Apple's Objective-C headers; one compiler keeps one libc++). Fruit/flecs need `cmakeBuildDir = "cmake-build"` (their Bazel `BUILD` file collides on a case-insensitive FS). C++ module scanning is off on Apple (the unwrapped `clang-scan-deps` lacks libc++ paths).
- GPU tests run one at a time (`RESOURCE_LOCK window`): on macOS `glfwInit` sometimes hangs when two processes start together. A skipped GPU run still counts as passed in ctest: check for `[ gpu      ] backend ...` lines. `PLUM_BGFX_RENDERER` and `PLUM_GPU_TEST_BACKENDS` select backends.
- Linux/X11: `glfwCreateWindow` blocks until the window is visible; from the Claude Code session it spun in `waitForVisibilityNotify` (hidden windows are fine). GPU access outside NixOS may need nixGL.
- Debug preset links `compile_commands.json` into the source root for clangd.
- Sanitizers: an ASan+UBSan build by hand (`-fsanitize=address,undefined` in C/CXX/linker flags, `-B build/asan`) ran the whole suite clean; flecs itself is uninstrumented.
- `PLUM_VERIFY_LAYOUT=1` (set for all ctest runs) re-lays out cached roots and counts mismatches; it must stay 0.

## Step 2: roadmap (open points only)

Completed items are removed from this list (owner, 2026-12-17); what was built is described in the notes below and in git history.

1. **Weaknesses and risks** (project analysis 2026-12-16, added by the owner; the other points of that analysis are done):
   1. *Layout granularity:* a change re-lays out its whole layout root (twice with wrapping text); a candidate is caching measured sizes per subtree. The scene pass is plain recursion.
   2. *Coverage gaps:* the rounded-corner and shadow GPU tests ran on Metal only; no real browser/mobile GPU test; no Wayland, Windows or ARM build or CI; no IME (blocks CJK input).
2. **Open points** (collected 2026-12-13 at the owner's request; order not decided):
   1. *Widgets:* snapping: eased snapping and snap areas (the owner chose instant snapping and circular radii for now, 2026-12-18), moving a snapped item between points by keyboard, a browser-test step for the Gallery's Snapping page (sockets and wire ends log no anchors: they have no `LayoutRect`), sockets sticking out at the canvas edge (`confine` keeps the box inside, not its sockets: half-clipped sockets and wire ends; options: inset sockets, a margin for `confine`, confining by the subtree's extent), a warning or support for laid-out snapped items (the follow pass skips items a `LayoutContainer` places; now they must be `Floating`), snapping across native windows (the search covers the drag's own window only), accessibility for snapping (announcing a capture, exposing connections such as "plug connected to C.in"; drags have no accessible equivalent yet), lifting items snapped to a dragged subtree mid-drag from code (`CarriedByDrag` is computed at drag start), `effectiveDrawOrder()` including the drag lift (only the draw pass applies it, also for plain drags), a `SnapFollowed` event if app logic needs to react to being carried along (left out on purpose, 2026-12-18: `Snapped`/`Unsnapped` cover the logic, `PathThrough` the drawing); the switch track color fades with the knob; keyboard reordering of tabs (e.g. Ctrl+Shift+Left/Right) and middle-click to close; browser-test steps for the Gallery, submenus and tab dragging; keys pressed in the frame a context menu opens go to the old focus (the popup takes focus a frame later); Ctrl+click, submenus and their hover delay not yet tried by hand.
   2. *Animation:* animating laid-out entities (layout overwrites positions and sizes it places; e.g. a layout transition that eases children to their new places), keyframe sequences of more than two values.
   3. *Performance:* finer re-layout (1.1); draw-call reduction only if measurements call for it (measured 2026-12-16: not needed; options in "Rendering": a shared box/image shader, overlap-aware reordering); per-rect view rects instead of scissors and damage for order-only changes (see "Rendering").
   4. *Text and input:* IME composition, emacs-style Ctrl bindings on Mac text fields (Ctrl+A/E/K), explicit bidi controls (RLE, LRI, ...) and a forced paragraph direction, a caret affinity for soft-wrap boundaries, hit areas for text runs, kinetic (fling) scrolling for touch, key repeat acceleration for scrolling.
   5. *Paths:* hit tests on strokes and fills (a `PathVisual` does not take the pointer yet), layout measuring a `PathVisual` (now it needs a size given), a self-intersecting translucent stroke blends twice where it crosses, antialiased edges for bent images (the strip uses the image's own edges), a browser-test step for the Gallery's Paths page.
   6. *Rendering:* sRGB-correct blending and filtering, nine-slice images, resolution-aware (@2x) images, per-corner theme radius roles (the sandbox card's header takes `windowRadius` once, so it does not follow theme changes), rounded images (avatars), exact Gaussian shadow corners (the distance-based blur is a little fuller outside corners).
   7. *Platforms and testing:* native Wayland (needs a `wl_egl_window` for bgfx), Windows and ARM builds with CI runners; a test on a real browser GPU, especially mobile (medium precision); the minimized-window pause on a desktop (owner); kept frames and partial redraws on Vulkan/OpenGL/X11; an engine-level `TestId` for UI tests if apps want the sandbox's anchor scheme; a radio group step in the browser interaction test; the CMake package: no shared libraries, no pkg-config file, not tried on Windows; the web dependencies as a nix derivation (would cache them in the store, but CI's web job saves no store, so they are built through ccache for now).
3. **Desktop and games from one engine** (owner, 2026-12-17; order of the groups is the suggested order; IME and Windows builds are under 2.4 and 2.7):
   1. *Decide early (they shape the API; design note for the first two: `docs/design/accessibility-and-binding.md`, open questions at its end):* accessibility, the open parts (the tree, actions and the macOS adapter exist, see "Accessibility"): Windows and Linux adapters (`accesskit_windows_subclassing_adapter_new` on the HWND, `accesskit_unix_adapter_new`), text runs for character-wise reading of text fields, scroll actions, live regions for status text, a check with a screen reader in Safari and Chrome (Firefox done; CI checks Chromium's tree), editing text fields through the page's elements (mobile screen readers type into the focused element); native windows, the open parts (see "Several native windows"): owner windows on Windows/Linux (X11 transient hint compiled, not tried), checking on Vulkan/OpenGL/D3D that a window not drawn into keeps its picture while another presents (checked in bgfx's Metal source only), a preview of a torn-off tab following the pointer, a drop where windows overlap going to the bar in the window in front (now the first matching bar wins), keeping a native window on screen when the user resizes it or the monitors change while it is open (made windows are kept on screen, see "Several native windows"), trying by hand what the session has not driven yet (the native modal dialog's buttons, VoiceOver in a second window, right clicks and context menus in a native window), frames during live resize on Windows/X11 (GLFW blocks there too; only macOS is handled); directional focus navigation (arrow keys and gamepad move to the nearest control in that direction, in `FocusManager` next to the Tab order).
   2. *Embedding in games:* rendering the UI into a texture (world-space panels, in-game screens, post effects; the partial-redraw canvas is already a render target); the UI rendering into views the game chooses, between its own passes, instead of owning `bgfx::frame()`; custom shaders per UI element (materials).
   3. *Desktop:* sharper small text (snap baseline and x-height to the pixel grid, slight stem darkening at 11-13 px on 1x screens); native file dialogs, the macOS menu bar, files dropped from the OS, per-monitor DPI changes; virtualized lists (entities only for visible rows; build on `bindEach`, see "Keyed lists") and table/tree widgets.
   4. *Games:* gamepad input in the platform layer (buttons, sticks; drives the directional focus navigation).
4. **Persistence** (owner, 2026-12-18; design in `docs/design/persistence.md`; open points collected 2026-12-18):
   1. *Behaviour:* tabs are matched by label (duplicate or translated labels mix up; a per-tab key would fix it); closed tabs come back (closing is not saved; the Gallery's closed pages reappear at the end); a dialog not opened in a run loses its saved place (only used keys are written; a `store.keep(prefix)` could keep them); text fields keep only their text (not caret, selection, scroll or undo); two running copies of an app share one file (last write wins, no locking); a killed process loses up to a second of changes (the file's write delay).
   2. *Not tried:* full screen and window placement on Windows/X11 (`glfwSetWindowMonitor`, frame sizes, monitor sizes in physical pixels); maximize and full screen of an owned (child) window such as the sandbox's Mirror on macOS (full screen may be refused for child windows); the macOS full screen at start-up shows the window first, then animates into full screen.
   3. *Tests:* a browser-test step that reloads the page and checks the restored state.
5. **Dev mode, Inspector and templates** (owner, 2026-12-21; design, decisions and work chunks 1–17 in `docs/design/dev-mode-and-templates.md`): a dev mode switched by a function and compiled out without overhead; an Inspector in a native window (own flecs world) with dockable tabs (entity tree, entity detail with editable components, entity render); a select mode picking any visual in the application's UI; move/scale/rotate handles; an engine undo service; templates whose changes reach their instances at once, with named parts and compiled-in behaviors. Open decision: the template file format (D9, at chunk 13). Open: chunks 4–16 (next: chunk 4, the undo service).

Out of scope for now: font hinting (sharper small text is approached differently, 3.3); an asset pipeline.

## Not verified (beyond the roadmap)

- GPU tests run on Metal (recent features) and earlier on Vulkan/OpenGL/GLES (GTX 1070) for text, boxes and images; rounded corners, shadows, clip chains, partial redraws, kept frames and several surfaces only on Metal. No GPU tests in CI.
- `precision highp` requests are unverified on hardware that honours mediump.
- Hidden-window rendering (guide pictures, GPU tests) is untried on Linux/X11 and Wayland.
- The calculator, clock and plum examples' web builds were not run in a browser (the clock's and plum's not even built for the web). The sandbox's worker-thread demo, menu check marks, nested windows (presses/drags), the Gallery layout grip and the About dialog were not tried by hand.
- `ui_bench` has not run on Linux/Vulkan or the web build.
- The curve shader (strokes) and path fills ran on Metal only; not yet on Vulkan/OpenGL or in a browser (WebGL: the curve shader uses 13 attributes and 12 varyings, within GLES 3.0's minimums). The sandbox's Paths page was looked at on macOS (Stroke and Chain looks); dragging the handles, Rope, Dots and Move were not tried by hand.
- `Application::seconds()` across a real minimize or a background browser tab was not tried by hand (unit-tested with a fake clock).

## Notes by area

### CI and browser tests

- `.github/workflows/ci.yml` (GitHub-hosted, private repo, account minutes): job `native` = `nix build` (tests included); job `web` = web build + `tests/web/accessibility_web_test.js` (Node) + `tools/web-smoke-test.sh` + `tools/web-interaction-test.sh` (headless Chromium/SwiftShader). `ci-macos.yml` is **manual only** (owner: macOS minutes bill at 10x): `gh workflow run ci-macos.yml --ref <branch>`.
- Caches: nix store via `cache-nix-action` (needs `permissions: actions: write`, otherwise it silently saves nothing; only the native job saves, both stores must fit GitHub's 10 GB), Emscripten cache and ccache via `actions/cache`. Check `gh cache list` for a `nix-native-Linux-*` entry.
- The interaction test drives Chromium in real time over the DevTools protocol (Node's WebSocket). The sandbox logs `sandbox: anchor <name> x y w h` after its first frame and `sandbox: ...` lines from handlers (`report(...)`); the test waits for them. Don't use `--virtual-time-budget` (no frames between events). Chromium is started from its store path so `$!` is Chromium (killing the `nix shell` wrapper broke cleanup once).
- On the Mac: `CHROMIUM=<path>` with nixpkgs' `google-chrome` (`NIXPKGS_ALLOW_UNFREE=1 nix build --impure`, store only, a GC removes it). Headless Chrome on macOS stops `requestAnimationFrame` after the first input, so on Darwin the script opens a window off screen instead.
- Slow SwiftShader frames put several input events into one frame; widget code must not assume one key per frame (e.g. tab arrows count from `Tabs::selected`).
- Keys sent in the frame that opens a popup still go to the old focus (the popup is built and asks for focus after that frame's keys). The test waits for the popup's element in the page's accessibility copy (`expectElement('[role=menu]', ...)`) before typing into it; a fixed sleep failed on CI once frames got a little slower (2026-12-18).

### Installed package

- `PLUM_INSTALL` (on by default, web included) installs static libraries, headers and `lib/cmake/Plum` (`PlumConfig.cmake`, `PlumTargets.cmake`, version file with `SameMinorVersion`, and `FindFruit.cmake`/`FindAccessKit.cmake`). `Plum::plum` links what an app needs; every module is `Plum::<name>` (`EXPORT_NAME` without `plum_`), also as aliases in the build tree for `add_subdirectory`/`FetchContent`.
- The config finds the dependencies again (`find_dependency`; Tracy and AccessKit only when the build had them, `PLUM_PROFILING`/`PLUM_ACCESSKIT` record that). Include paths are `BUILD_INTERFACE` only (installed: `include/`); `plum_render_pipelines`' `src/` is for the GPU tests only. Warning flags reach targets as compile options taken from `plum_warnings`, not as a link, so the export does not mention them.
- Test `package_consumer` (`tests/package/check_package.cmake`): installs the build into `build/<preset>/tests/package/prefix`, fails if an installed `.cmake` file names the build or source tree, builds `tests/package` (the calculator and `package_check`, which shapes text and registers ECS components) against it with the build's compiler, generator, prefix path and dependency `_DIR`s, and runs `package_check`. Runs in `nix build` too. `tools/web-package-test.sh` runs the same for `build/web` (Emscripten toolchain, `package_check` in node; CI's web job runs it).
- Web: `cmake/web-dependencies` (own CMake project) builds flecs, Fruit, FreeType, HarfBuzz (single-file), glm and bgfx/bx/bimg with their own install rules into `build/web/web-dependencies/prefix`; `PlumWebDependencies.cmake` runs it at configure time when a stamp (source store paths, the project's hash, compiler, toolchain) changes, then uses `find_package` (prefix in `CMAKE_FIND_ROOT_PATH`: Emscripten's toolchain searches only below it). `bgfx::shaderc` (native) must exist before `find_package(bgfx)`, whose config otherwise makes one from `find_program`. flecs' package names its static library `flecs::flecs_static` (`PLUM_FLECS_TARGET`). The web package copies that prefix into PLUM's, installs `share/plum/accessibility_web.js` (linked through `$<INSTALL_PREFIX>`), and `plum_core` passes `-fexceptions` to consumers; `PlumConfig.cmake` makes the GLFW port target itself.

### Platform and web

- `IWindow` (GLFW): pointer (logical pixels, event-based buttons with their positions, wheel, modifiers), `inputEvents()` (`KeyEvent` with engine `Key`s, `TextEvent` for text entry: never use key codes for text), clipboard, `hadInput`, `isVisible`, `isFocused`, `wake()` (thread-safe), `takeContentLost()`. GLFW callbacks fill pending buffers that `pollEvents()` hands over (browsers deliver events between frames).
- `Application`: on-demand frames (`setOnDemand`, `requestFrameIn`; draws on input, 3 settle frames, requested frames; else sleeps in `waitEvents`), frame rate limit (120 focused / 30 unfocused; macOS stops vsync for background windows), pause while invisible, `setWindowSystem` for several windows. `UiSystem::nextFrameIn` collects demands (animations, smooth scroll, caret blink, tooltip delay, ...).
- macOS: AppKit runs its own event loop while a title-bar button is held or during live resize; `IWindowSystem::setModalLoopFrame` keeps frames coming through a `CFRunLoopTimer` in `NSEventTrackingRunLoopMode`. A window macOS reports occluded draws into a never-presented texture on Metal, so leaving occlusion counts as lost content. macOS leaves no key window when a focused child window closes: `UiSystem` focuses the main window.
- Web (Emscripten, WebGL2/GLES 3.0): bgfx/bx/bimg, flecs, Fruit, FreeType, HarfBuzz built from the pinned sources into a prefix (`cmake/web-dependencies`, see "Installed package"); shaders compiled by the native `shaderc`. Page `sandbox/web/shell.html`. `-sSTACK_SIZE=1MB` for every web program (64 KiB overflowed). libc++ `std::ifstream` traps in wasm: files are read with C stdio. Clipboard: a JS `paste` listener feeds text events (browsers forbid synchronous reads). The canvas follows the window's CSS size and `devicePixelRatio`. Ctrl+click follows the host's shortcut style.
- HiDPI: `beginFrame(size, contentScale)`; layout snaps to physical pixels; `PLUM_CONTENT_SCALE` overrides the scale.
- Shortcut styles: `ShortcutStyle{Standard, Mac}` from the host (`hostShortcutStyle`, on the web from the user agent), overridable per world. GLFW on macOS sends no char events while Cmd is held.

### Rendering

- Primitives `Box` (center, size, rotation, transform, colors per corner, corner radii, border, blur), `Text` (UTF-8, Slug font), `Image`; each with layer, z, stack (stacking context rank), clip rect and `clipId`. `DrawList` stable-sorts by (layer, stack, z, material) and batches by kind/layer/material (16384 quads max). Pixel-space ortho projection, premultiplied blending (`ONE, INV_SRC_ALPHA`). Shaders in `render/shaders/`, compiled to SPIR-V, GLSL, ESSL and Metal and embedded.
- Boxes: one shader for all (signed distance to the rounded rect, antialiased at any rotation; border inside the edge; Gaussian-ish blur for shadows via an erf approximation, same formulas on the CPU in `box.hpp` for tests).
- Images: RGBA8 premultiplied with mips; up to 512 px into 2048² atlas pages (guillotine packer, 8-texel edge-repeating gutters), larger ones own textures; `ImageId` = slot + generation; removal deferred until after `bgfx::frame()`. `uv` outside [0, 1] is unsupported for atlased images. Boxes and images don't batch together; a shared shader or overlap-aware reordering would cut draw calls further (measured: not needed, ~3 calls for a 200-row list).
- Clipping happens in the shaders: clips are a table (RGBA32F texture, `IRenderer::addClip`) of chains (rect + optional rounded/turned shape + parent, max depth 8); vertices carry the row. Turned and rounded scroll containers clip exactly; picking tests the same shapes.
- Partial redraws: the frame is drawn into a canvas render target; `computeDamage` compares per-quad footprints (hash, bounds, opaque rect) with the last frame, only damaged rects are cleared and redrawn, then the canvas is copied to the back buffer. Frames without damage skip the copy and `bgfx::frame()` (kept frames) unless content was lost, a screenshot is pending or GPU resource work is queued. `PLUM_PARTIAL_REDRAW=0`, `PLUM_DEBUG_DAMAGE=1`. Not detected: two identical quads swapping order.
- Several surfaces: `addSurface(IWindow&)` per native window (swap-chain frame buffers, own draw list/clips/canvas/damage), one `bgfx::frame()` for all.
- Paths (`render/path.hpp`, `stroke.hpp`; design and stages in `docs/design/paths.md`): `Path` with lines, Beziers, B-splines (exact Bezier extraction) and closed subpaths, flattened to quadratic pieces; `drawPath` strokes them with one distance-field quad per piece (`QuadKind::Curve`, `fs_curve.sc`): caps, joins, miter limit, dashes (round caps give dots), width and color stops; fills (nonzero) as Slug glyphs of the path's outline (`PathFills`, `SlugOutlineSet`, cached per normalized shape); chains (`path_chain.hpp`: `placeAlongPath` for links/beads, `drawPathImage` bends an image along a path as a strip of image quads); ECS: `PathVisual`, `PathImageVisual`, `ChainVisual` (sandbox Gallery "Paths" page, guide recipe "Curves and chains"); joints split by a hard bisector cut, so translucent strokes cover each pixel once (self-intersections still blend twice). `tests/curve_reference.hpp` is the CPU port of the shader; the GPU test matched it exactly on Metal.
- Measured and not adopted: static + dynamic layers instead of partial redraws (UI animations sit under later content, so too much got promoted; partial redraws were as fast or faster).
- `requestScreenshot` (BGRA/flipped -> RGBA) for guide pictures and GPU tests; `stats()` (draw calls, quads, redrawn fraction, GPU ms, upload bytes).

### Text

- Slug (Lengyel's public-domain algorithm, reference shaders MIT, credit "Slug shader code Copyright 2017 by Eric Lengyel.", `licenses/`): per font a curve texture and a band texture; each glyph is a quad whose pixel shader computes coverage from the Bezier outlines. `tests/slug_reference.hpp` is a C++ port of the reference pixel shader used to check the GPU output. No hinting; outline glyphs only (no color emoji).
- `SlugFont` builds glyphs on demand and only appends texels; changed fonts upload only new rows. `IFontCache` shares fonts per path; `FontHandle`s are ref-counted.
- Shaping: HarfBuzz (private to `plum_text`), cached runs per (features, string); OpenType feature strings on text and fields; font fallback chains (itemized per code point); implicit bidi (UAX #9 without explicit embeddings, W4-W6, L3/L4) implemented on HarfBuzz's Unicode functions. Carets per character, also inside ligatures and RTL runs. Measuring, drawing, wrapping and editing all go through the same shaped runs.
- `TextEditor`: UTF-8 caret/selection, word moves, undo groups, max length, filters, multi-line with soft wraps and a goal column.
- Test fonts: Inter (TTF + OTF, OFL), Noto Sans Hebrew/Arabic subsets (`tools/make_test_fonts.sh`).

### ECS: scene, input and layout

- Scene: `Transform2D` relative to the `ChildOf` parent, one depth-first pass (plain recursion, not flecs systems: cascade queries would break sibling draw order). Sibling order needs flecs `OrderedChildren` (added with every `Transform2D`). Visuals, layout and widget components bring a `Transform2D` (`With`).
- Stacking contexts form a tree flattened into ranks (siblings by `order`, raised on press and on focus); a context's area blocks picking behind it; popups are outermost contexts; modals are roots. Change `order` with `set`, not `ensure`.
- Picking and every pointer measurement work in the entity's own coordinates (inverse world transform), never upright bounding boxes (see CLAUDE.md "Pointer input").
- Pointer: `Hovered`/`Pressed` tags, `Click` (bubbles, `handled`), drags (`Draggable`, grabbed point kept under the pointer even while parents animate; `confine` keeps the turned/scaled shape inside the parent's rect, owner 2026-12-18), drag and drop (`DropTarget`, `BeingDragged`), `PointerHeld`, right clicks -> `ContextRequested`; with the Mac style Ctrl+click becomes a right click.
- Snap points (`SnapPoint{accepts, radius, capacity}`, `snap.cpp`; owner's design 2026-12-18): a drag of an accepted `dropKind` puts the item's anchor (`SnapAnchor{local, entity}`, a point of the item or of any descendant, else its centre) exactly on the nearest point in reach (distance in the point's own coordinates); released there the item gets the exclusive pair `(SnappedTo, point)` and `updateSnapAttachments` keeps it on the point. Items are moved, never reparented (the point's clipping must not apply). Events `SnapEnter/Leave`, `Snapped`, `Unsnapped`; `SnapHovered` lights the point via state colors. While dragged, what an item carries (items snapped to it, chains of them, `PathThrough` paths through them) gets `CarriedByDrag` and draws lifted with it (owner noticed a dragged node covering its own wire ends, 2026-12-18). Instant snapping and circular radii by the owner's choice; the sandbox's Snapping page wires node sockets with curves and has a plug that snaps by its laid-out dot.
- `PathThrough{points, build}` (`path_through.cpp`; owner, 2026-12-18): a `PathVisual` kept running through other entities by comparing their final world positions each frame (after the last snap attachments in `UiSystem::update`), not by events, so every kind of movement is covered (code, animations, moved ancestors). The Snapping page's wires and the Paths page's spline and control polygon use it; builds that read other state (look, Move offset) clear `last` to rebuild. A dedicated "carried along" snap event was considered and left out: `Snapped`/`Unsnapped` cover the logic, `PathThrough` the drawing.
- Composition (`ecs/spawn.hpp`, header only; owner, 2026-12-18): `spawn(parent, components...)` / `compose(entity, components...)` set component values left to right (empty types are added as tags); bundles derive from `plum::Bundle` and are unpacked with C++26 structured binding packs, no reflection (P2996 is in GCC 16 but not in clang 22, so it cannot be used on macOS or the web yet). Engine bundles: `surface(color, radius)`, `floatingAt(position)`; the sandbox adds `placedAt(position, z, layer, rotation)` (`sandbox.hpp`, replacing its old `place()`/`child()` helpers). The sandbox, examples and guide recipes create every entity this way (owner, 2026-12-18: they demonstrate best practices; see CLAUDE.md); named children use `spawn(...).set_name(...)` (`world.entity(name)` looks the name up at the root first). A bundle marker as a member `using` alias was dropped because GCC warns about unused local typedefs in function-local bundles.
- Keyboard: `FocusManager` (Tab order in scene order, `OutOfTabOrder`, focus requests, modals keep focus inside and restore it after), keys and text bubble from the focused entity or go to the root.
- Layout: flexbox-like (`LayoutContainer`/`LayoutItem`: fit/fixed/grow/percent, min/max, shrink, align/alignSelf, justify, `pushToEnd`, wrap) and grids (`columns`); wrapping text takes a second pass. Children with a `Transform2D` are laid out unless `Floating`. Layouts are reused per root until an input changes (`LayoutInputs` copies compared every frame, structural observers, `markLayoutDirty`). Not done: grid spans, separate row/column gaps, `align-content`.
- Scrolling: `ScrollContainer` (wheel chaining, scrollbar track entities, smooth scrolling, scroll keys, auto-scroll while dragging, reveal on focus).
- Frame order (`UiSystem::update`): posted work, animations, bindings, scrolling, layout + widgets until stable, world transforms, snap attachments, pointer, focus, text fields; then layout/widgets/bindings again when the frame's input may have run handlers (so a click shows its result in the same frame); snap attachments once more; `runAfterEvents`; `PathThrough` paths; accessibility. Code that runs the steps itself (`ui_bench`, the guide's step list) must do the same.

### ECS: widgets

- Building blocks `makeLabel`, `makeButton`, `makeWindow`; widgets: checkbox, switch, radio group, slider, dropdown (groups, disabled, multi-select, type-to-search), number field, progress bar, color picker, tabs (vertical, closable, reorderable, detachable), context menu (separators, submenus with hover delay and safe triangle), tooltip, text field (multi-line, password, filters), reorderable children, resize handle, `ClipsChildren`, shadows, gradients, borders, theme roles (`Theme`, `Themed`, radius roles).
- A new widget: its own file in `plum/ecs/src/widgets/`, its steps declared in `widget_parts.hpp`, a `forEachWidget<C, Ready>` line in `updateWidgets`, components in `registerWidgetComponents`, their roles and fields in `reflection.cpp` (`ReflectionTest` fails for any engine component without a role; add new components to its `buildEverything` if they appear only when used). Create popups and parts in the update step, not in event handlers. Code changing layout inputs in place must call `markLayoutDirty` (the verify mode catches misses).
- flecs pitfalls met in widget code: observers created with `entity.observe` are child entities (filter when walking children); adding a tag to a child while iterating `children()` skips rows (collect first); reading a component through a pointer after adding a tag can dangle (copy first); `world.each` with a reference to a tag crashes (use `with<Tag>()`); only `modified`/`set` changes are seen by the widget observers (`ensure` alone shows next frame).
- Modals (`Modal{closeOnEscape, closeOnOutsideClick, dim}`): everything drawn below the active modal is blocked; Escape/outside clicks emit `CloseRequested` only when flagged.

### Event handlers and flecs

flecs 4.2 cannot (1) create an observer for an event while that event is delivered, or (2) delete an ancestor of the entity an event is delivered on (crashes). Inside handlers flecs also defers operations (new entities have no components yet) and hands out stage-bound entities that must not be kept. Owner's decision: `afterEvents(world, fn)` runs such work at the end of `UiSystem::update`. **On every flecs upgrade (owner request):** check whether both cases still crash (a Click observer creating 100 Click observers with 200 existing; a child's observer deleting its parent); if fixed upstream, `afterEvents` becomes optional and the guide's pitfall can go.

### Dev mode and templates

- Design, decisions and chunks in `docs/design/dev-mode-and-templates.md` (roadmap item 5).
- Chunk 1 (spike, 2026-12-21; `tests/two_worlds_test.cpp`): a second `flecs::world` with its own `UiSystem`, sharing the window system, main window and renderer, works on desktop without engine changes: its `NativeWindow`s get their own OS windows and surfaces, each world takes only its windows' input, an application-modal dialog blocks only its own world, frame demands are per world (the loop takes the minimum), one `SettingsStore` serves both under separate keys. Found for later chunks: accessibility must serve the second world's native windows only (it would replace the main window's tree), `setUiWakeup` per world, a reserved draw layer (255) for dev content drawn into the main window, input arbitration on the web (in-canvas Inspector). Not run on a GPU yet (`NativeWindow` has no hidden flag). The fake windows of the native-window tests moved to `tests/fake_windows.hpp`.
- Chunk 2 (dev module skeleton, 2026-12-21): CMake option `PLUM_DEV_TOOLS` (on in the debug, gles and web presets; off in release and `nix build`; the web preset has it "for now", owner 2026-12-21), passed as `PLUM_DEV_TOOLS=0/1` by `plum_core` so the libraries and the application agree on `UiSystem`'s layout. `plum/dev` (`Plum::dev`, in `Plum::plum`): `dev::install/setEnabled/isEnabled/inspectorWindow`, `kAvailable`, `kDevLayer` (255); without dev tools an INTERFACE target with inline no-op stubs. `UiSystem` has a `DevHooks` pointer (only with dev tools) called at the end of `update` and `draw`; the Inspector (`plum/dev/src/dev_mode.cpp`) is a `DevHooks` owning its own world and `UiSystem`, made at the first enable, updated only while open (one more update after closing removes the OS window and surface). Engine additions: `AccessWindows::NativeOnly` for `setAccessibility`, getters `windowSystem()/mainWindow()/accessibility()`, `shareAssets(from, to)`. The Inspector so far shows the application's scene entity count; F12 or its close button toggle. Sandbox: Settings > Dev mode (the loop keeps the switch in step; reports `dev mode on/off`), the old "Inspector" demo window renamed Mirror (anchors `Mirror*`, reports `mirror ...`, `Persist{"mirror"}`). Checked by hand on macOS/Metal: F12 opens the Inspector as its own OS window drawn by the second world while the application keeps animating, F12 closes it. Release build: test `dev_tools_compiled_out` checks the sandbox has no Inspector or `DevHooks` symbols. On the web the Inspector is a window in the page on the dev layer.
- Chunk 17 (the Inspector in the page, 2026-12-21, pulled forward by the owner): `DevHooks::beforeUpdate` sees each frame's input before the application's `UiSystem` and returns the application's share. With an in-page Inspector (`InCanvasWindow`) it gets the pointer while over it (`pickTopmost` on its root) or while a press begun on it is held, and the keys after a press on it until a press elsewhere; the application then gets the pointer at (-1e6, -1e6) without buttons or wheel. The toggle key is read from the raw input. `InCanvasWindow::close` (the title row's close button) is new. The sandbox reports `anchor InspectorTitle`/`InspectorClose` for the in-page Inspector; the browser test drags it by its title, closes it with its button, reopens it (it comes back where it was dragged: persisted) and closes it with F12 (`interaction-test-dev-mode.png` shows it open). No accessibility for the in-page Inspector yet (its `UiSystem` serves native windows only; in the page it would need its own part of the page's tree).
- Chunk 3 (reflection, 2026-12-21): `plum/ecs/reflection.hpp` describes every engine component with flecs meta (in `plum_ecs`, not `plum_dev`: templates will need it without dev tools; nothing is registered unless `registerReflection` is called, which the Inspector does for the application's world when dev mode first turns on). Every component has a role (`Editable`, `Computed`, `Internal`, `Event`, `Value`; `detail` and anonymous-namespace ones count as internal); editable ones list the fields an application sets, not their bookkeeping. Values are JSON (flecs' serializer): enums by name, optionals as `[]`/`[v]`, entities by path, infinity as `"Inf"`. `writeField` parses into a copy and commits only a complete parse, then `modified` + `markLayoutDirty`. `reflect<C>(world)` describes application components. No sandbox demo: nothing user-visible until the detail panel (chunk 7). A text field's text is not a field (it lives in `TextEditor`); chunk 7 may add a pseudo-field.

### Settings and persistence

- `plum/settings` (`SettingsStore`, design `docs/design/persistence.md`): keys to text values, loaded from a backend at start, written by `flushIfDue` one second after the first change (file: temp file + rename, in the per-user directory of `SettingsConfig::application`) or at once (web: one `localStorage` item). Opt in (`SettingsConfig::saveBetweenRuns`, owner 2026-12-18; otherwise memory only); only keys read or set in the run are written (owner, 2026-12-18: stale keys must not pile up). `PLUM_SETTINGS_PATH=<file|none>` overrides. `persistent(store, key, fallback)` gives a `State` that starts with the saved value; `UiSystem::setSettings` syncs them each update and asks for the frame that writes. `forget()` clears and stops saving for the run (the sandbox's Settings > Forget).
- The engine saves view state and settings only; documents and game saves stay the application's (owner's question 2026-12-18, answered in the design note).
- `Persist{key}` (`ecs/persistence.cpp`): native windows (position, size; `NativeWindow::position` now follows the OS window both ways, in-canvas windows too), freely placed entities (position, kept inside the main window), scroll offsets (pending until the content reaches them, applied in that frame), tabs (selection and order by label), resize grips (target size). Restored at the entity's first update, before layout; saved after that only. Text fields keep their drafts (`key/text`; never password fields; owner 2026-12-18; the layout panel's fields). Tabs moved between two app-made bars of a group return to the bar they were moved to (owner, 2026-12-18; the Gallery's Windows page has such a pair). Detachable persisted tabs save their torn-off windows and tear the tabs off again on restore (checked by hand: the Widgets window's Progress tab reopened in its own window at the saved place). The main window: `setSettings(store, "window/main")` + `restoredWindowConfig`.
- The sandbox's windows (`remembered(window, key)`), the Gallery's and Widgets' tabs, the scroll list, the layout panel's grip, the Mirror window (then called Inspector) and the main window persist; checked by hand on macOS with a hand-written settings file (2026-12-18): windows, tabs, scroll and settings came back, the main window's y moved by 1 px on the first restore only (GLFW/AppKit placement), then stayed.
- Saved scroll offsets wait at most `kScrollWaitSeconds` (2 s) for content, then scroll as far as it goes; in-canvas windows open at least 48 px inside the page; a second entity with an existing `Persist` key prints a warning. The sandbox's theme (Scroll list dropdown) and accent color are persistent States.
- The sandbox's Settings window (sound, vsync, detail) is persistent; it reports `sandbox: settings in <location>` at start. The browser tests start with fresh profiles, so saved state does not leak between runs.

### Animation

- `ecs/animation.hpp`: `Animated` callbacks, and field animations without callbacks: `animate(entity, Tween | Rate | Transition | Spring)` on any float/vec member (`field(&C::member)`) or named read/write pair; `spin()`, easings incl. `cubicBezier`, `AnimationFinished`, stop/pause/`animationTarget`. Transition and Spring follow values code sets; `updateAnimationTargets` (in `UiSystem::update` after the handlers) keeps a click's change from showing for a frame before the move. Owner chose all four kinds and arbitrary fields (2026-12-17).
- Tracks live in a world singleton keyed by entity id, not in components, so `animate` inside handlers is not deferred.
- `Application::seconds()` is the pause-aware clock (time paused while nothing is visible, browser gaps > 0.5 s) that the sandbox, calculator and guide pass to `ui.update`. Widgets read time from the `AnimationClock`, so they follow it.
- Layout overwrites what it places: animate Floating entities or fields layout does not write (roadmap 2.2).

### States and bindings

- `State<T>` (`core/state.hpp`): shared cell, version counter, reads recorded inside bindings; debug builds assert on use from another thread. `bind` (two-way, code wins a same-frame conflict), `effect`, `bindText`, `bindShown`, `bindWith<C>`; `updateBindings` repeats while bindings set States (max 8 rounds).
- Threads: `uiPoster(world).post(fn)` from any thread, run first in the next update, wakes the window.
- A widget's own event is delivered before its bound State follows: react with `effect`, not in the handler.

### Keyed lists

- `bindEach(container, State<std::vector<T>>, key, makeRow)`: one row per item matched by key; kept rows are the same entities (focus, scroll, typed text stay) and only changed items' rows re-run; a row writing its item State writes back into the list unless the list changed (list wins).
- Not done: virtualization, animated moves, binding to a field of a row's item.

### Accessibility

- `plum/accessibility`: `IAccessibility` with engine-owned node/update/action types. macOS: AccessKit's subclassing adapter on GLFW's NSWindow (one per native window). Web: always on, a hidden ARIA element per node (`accessibility_web.js`, an Emscripten JS library: methods must be `function` expressions, run-time state made at run time). Other platforms: a never-active implementation.
- ECS: `Accessible{role, name, description, hidden}`, tree built from widgets, sent as diffs only while active. AccessKit panics (and aborts) on an update inconsistent with the tree, so the builder always sends complete change sets. Bounds are physical pixels relative to the window, y down.
- Checked: VoiceOver natively and in Firefox (owner); CI checks Chromium's tree. Cost ~0.2 ms per frame for 128 nodes.

### Several native windows

Design and owner's decisions in `docs/design/native-windows.md`.

- Maximized and full screen (owner, 2026-12-18): `IWindow::isMaximized/setMaximized/isFullscreen/setFullscreen` (macOS full screen is the native Space one through `toggleFullScreen:`; elsewhere `glfwSetWindowMonitor` on the monitor showing most of the window), `WindowConfig` and `NativeWindow` flags (two-way), persisted with the normal geometry kept. Checked by hand on macOS: the main window reopened in full screen from settings with its normal place kept. Windows/X11 monitor full screen untried. The sandbox: Settings > Full screen (main window), Mirror > Maximize.
- `IWindowSystem::monitors()` (GLFW: name, bounds, work area, scale, primary; owner asked 2026-12-18); windows made at a position are kept inside a monitor's work area, frame included (`WindowConfig::keepOnScreen`, `keepOnScreen()`): a saved place on an unplugged monitor lands on the primary (checked by hand: a main window saved at 3000,2000 opened at 190,164 on a 1470x956 laptop screen). The sandbox reports `sandbox: monitor ...` at start; the Mirror window lists them.
- `IWindowSystem` owns GLFW and polls all windows; `NativeWindow` entities get an OS window, a renderer surface, their own input/focus/accessibility, and are laid out at their size (and kept at least as large as their content needs). `Modal` on a native window blocks the others. Tabs with `detachable` tear off into their own window and can be dropped onto another bar of the same `group` (matched in the bar's own coordinates). Without a window system (web), native windows become in-canvas windows on the highest layer.
- Driving the sandbox on macOS from the session (owner granted accessibility permission): `osascript` System Events for window/button positions and `set frontmost`; JXA with `CGEventCreateMouseEvent` + `CGEventPost` for presses and drags (bring the sandbox to the front first). Window screenshots: `screencapture -l <CGWindowID>`. Inside the session `top`/`ps -o time` are not permitted; measure CPU with `getrusage` in-process.

### Performance

- `ui_bench [rows] [frames] [static] [ui]` (release): at 200 rows / 1516 entities `UiSystem::update` ~0.75 ms on a static screen, ~3.7 ms when a label in the list's root changes every frame (full relayout of that root); 3 draw calls. Text outside its clip is neither shaped nor drawn.
- Sandbox: ~9% of a core with demo motion, ~1% idle with on-demand frames.
- Profiling: `tools/profile.sh [sandbox|bench] [--memory]` builds with Tracy and opens the profiler; zones cover every frame phase. Hot paths without zones on purpose: shaped-run cache hits, `measureText`, the per-entity scene recursion.

### Sandbox, guide and examples

- The Gallery's vertical tab bar now holds 11 pages and the window starts at y 28 so it leaves the Widgets window's Copies field free; a further page needs another layout (e.g. a scrolling tab bar or a second gallery window).
- The sandbox shows every feature in windows by topic (Settings, Widgets, Gallery with tabbed pages incl. Animation, Paths and Snapping, layout panel, scroll list, accent picker, ECS card) and reports actions as `sandbox: ...` lines for the browser test. On-demand by default (`SANDBOX_CONTINUOUS=1` for continuous); `PLUM_DEBUG_ATLAS=1` shows atlas page 0; F5 resets moved windows.
- Guide pictures and recipes come from `docs/examples/guide_examples.cpp` (see CLAUDE.md); `guide_images` writes the PNGs (own zlib PNG writer) and rewrites the guide's code blocks.
- `examples/calculator`: a one-file app (seven-segment display, num pad, keyboard) with only window, renderer and font cache.
- `examples/clock`: a one-file analog clock (round dial, Roman numerals, two hands, the numerals pointed at highlighted, HH:MM:SS below the center), one on-demand frame per second; looked at on macOS (Metal).
- `examples/plum` (target `plum_fruit`: `plum` is the engine's umbrella library): a plum from boxes and paths only (shaded outline fills, blurred-box shadow and shine, tapered strokes for crease, stem and leaf), no fonts or assets; looked at on macOS (Metal). Its parts need rising `DrawOrder` z: at equal z the draw list sorts by material before scene order.
- Test images are generated by `tools/make_test_images.py`.
