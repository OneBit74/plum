# PLUM: handoff to Claude Code

Read this first. It covers what the project is, what exists, what has **not** been verified, and what to do next. The roadmap is in `docs/ROADMAP.md`, notes per area in `docs/NOTES.md`. Details of the API are in the user guide (`docs/GUIDE.md`), data structures and algorithms in `docs/ALGORITHMS.md`, history in git.

## Goal

A cross-platform **2D engine** named **PLUM** (Portable Layout & UI Machine; owner, 2026-12-18): namespace `plum::`, headers `<plum/...>`, targets `plum_*`, macros and environment variables `PLUM_*`. Primary rendering needs: text, boxes, custom shaders, transparency.

- One UI system for **both desktop applications and games** (owner, 2026-12-17): people should learn one tool, not two. Features one side needs go into the shared engine, not a fork (see roadmap item 3).
- Long-term targets: Linux, Windows, macOS, x86, ARM, WebGL (this is why bgfx was chosen).
- First target was Linux x86_64 with GCC 16; macOS (Apple Silicon) and the web build work too; Windows (x86_64, ARM64) is cross-compiled.

## Chosen stack (decided by the owner, do not swap without asking)

| Concern | Choice |
|---|---|
| Language | C++26 (GCC 16 on Linux, clang 22 on macOS, web, Windows and for portable Linux programs) |
| Build / env | CMake (3.28+), nix flake |
| Rendering | bgfx (nix package built via bgfx.cmake, includes shaderc) |
| Windowing | GLFW 3.4 |
| Math | glm |
| ECS | flecs (v4 API) |
| Profiling | Tracy |
| Module composition | Google Fruit (dependency injection) |
| Tests | gtest / gmock |
| Text rendering | **Slug algorithm** (GPU Bezier-curve text), not an MSDF atlas; FreeType outlines, HarfBuzz shaping, libunibreak line breaking |
| Accessibility | AccessKit (`accesskit-c`, a Rust crate built from source by `nix/accesskit-c.nix`, for the cross builds by `nix/accesskit-c-cross.nix`) |

Fruit, flecs, bgfx and accesskit-c are **not in nixpkgs**; `nix/` builds them from pinned flake inputs with the engine's stdenv. bgfx.cmake FetchContents bx/bimg/bgfx, which the nix sandbox forbids, so those three are separate flake inputs pinned to the commits the locked bgfx.cmake declares: bump all four together. Before bumping flecs, see "Event handlers and flecs".

Why (owner, 2026-12-25; lesson 12 of the tutorial tells it to readers): together they are the owner's idea of the most modern C++ stack. flecs: archetype-based, promises faster iteration. Fruit: DI is overlooked in C++ and makes software testable and sometimes more composable; Fruit fits high-level modules best, Boost.DI low-level static DI. GLFW: relatively lean, but no strong case, and the number of patches it needed surprised the owner. Nix: reproducible build environments that are easy to share, less time spent on setup and troubleshooting. C++26: no legacy to serve; to learn and demonstrate what a modern standard does for software quality, and to explore reflection for better interfaces once the toolchains support it.

## Current state (2026-12-24)

Builds warning-free (`-Wall -Wextra -Wpedantic -Wshadow -Werror`: every preset and `nix build` set `PLUM_WARNINGS_AS_ERRORS`; checked on macOS debug, release and web, 2026-12-18; GCC on Linux is checked by `tools/check.sh`'s `linux` lane, on ARM, and by CI's `nix build`) and all tests pass (2255 in the debug preset, GPU tests included) on NixOS x86_64 and macOS Apple Silicon (Metal); `nix build` runs the tests; the web build runs in Chromium (CI) and Chrome/Firefox on the Mac.

Layout: `plum/<module>` (core, settings, platform, render, text, assets, accessibility, ecs, app, dev, testing), `template/` and `widget-template/` (what a new program or widget library starts from), `sandbox/`, `examples/`, `tutorial/`, `bench/`, `docs/`, `tools/`, `tests/`, `nix/`, `cmake/`; `ls` and the CMake files show the rest.

Licence (owner, 2026-12-22): MPL-2.0 for the engine, MIT-0 for `template/`, `widget-template/`, `examples/`, `sandbox/`, `tutorial/`, `docs/examples/` and the guide's code; the logo (`logo/`, and what `tutorial/logo.cpp` draws) is reserved (2026-12-25, `logo/LICENSE.md`); `THIRD_PARTY.md` lists the dependencies' licences and changes with them: after changing a pin or a dependency run `tools/notices.sh` (the test `notices_current` asks for it). New source files start with an SPDX header (the test `license_headers` checks it; `template/` has none on purpose).

The version is 0.3.0 (`plum/core/version.hpp`; the first release was 0.2.0, 2026-12-26): the API was reviewed and changed on 2026-12-24. What is promised, experimental or left out of the promise: guide, "What stays compatible".

Architecture decisions to preserve:

- **Fruit for services, not entities.** Window, renderer, caches, accessibility are Fruit components; per-entity data lives in flecs. Constructors use `INJECT(Class(Dep* dep))` with pointer parameters; components are composed in the app's `main.cpp`.
- **Interface/impl split.** Each module has an `*_api` INTERFACE target and an impl target with the third-party dependency. Tests link only the api targets, so they need no GPU or window.
- **`plum/ecs` is three targets** (2026-12-23): `plum_ui_core` (with `UiSystem`), `plum_widgets` and `plum_templates` on it, neither knowing the other; `plum_ecs` is all of them. The core calls nothing of the other two by name (notes, "Targets of `plum/ecs`"; the test `ecs_layers`).
- **C++26 is requested per target** through `plum_core`, never via a global `CMAKE_CXX_STANDARD`, so bgfx keeps its own standard.
- **Options and state are apart** (2026-12-24): a widget's component holds what the program sets, `<Widget>State` what the widget keeps (notes, "ECS: widgets").
- **Profiling goes through `PLUM_*` macros** (`core/profiling.hpp`); they compile to nothing without Tracy (web build).
- **Everything outside the renderer is in logical pixels**; `IWindow::contentScale()` converts.
- **The app decides** (owner's principle): modals do not close on Escape/outside clicks unless flagged, tab bars only *request* closing, etc.

## Building and environment

    mkdir -p .nix-profiles && nix develop --profile .nix-profiles/dev
    cmake --preset debug && cmake --build --preset debug && ctest --preset debug
    ./build/debug/sandbox/sandbox

`tools/check.sh` checks a commit in every lane on the Mac (native, clang-tidy on changed files, Linux in a VM, web, Windows, portable Linux programs in Debian, sanitizers, project template) and records what passed; `tools/check.sh --install-hook` makes `git push` to `main` ask for it and `git commit` check the format of staged lines (guide, "Checking a commit").

Other shells: `nix develop .#web` + preset `web` (Emscripten), `nix develop .#gles` + preset `gles` (Linux only, bgfx built for GLES through EGL). `nix develop .#windows` + preset `windows` (cross-compiles for Windows x86_64 with llvm-mingw; `PLUM_WINE` runs the tests). `nix develop .#windows-arm64` + preset `windows-arm64` (the same for Windows on ARM; its tests run on a hosted ARM machine only, `tools/windows-arm64.sh`). After changing the engine's shaders run `tools/d3d-shaders.sh` (Direct3D versions in git, compiled in Wine; the test `d3d_shaders` asks for it). `nix develop .#linux-portable` (or `-arm64`) + the preset of the same name (Linux programs and packages for Debian 12 and newer). `tools/serve-web.sh` builds and serves the web sandbox.

Pitfalls found so far:

- Use `nix develop --profile`: a plain shell is no GC root, and Determinate Nix's automatic GC deleted its packages mid-build. `nix develop <profile>` reuses the saved environment: after the flake's shell changes (e.g. the PLUM rename of the `ENGINE_*` variables) refresh it with `nix develop .#<shell> --profile <profile>`.
- nixpkgs' compiler wrapper adds `-O2` to every compile for its hardening option `fortify`, debug builds included. Off in the dev shell on macOS (notes, "CI and browser tests"); a build directory from before 2026-12-28 keeps its old objects until they are compiled again.
- The git repo must use SHA-1 objects (nix/libgit2 and GitHub cannot read SHA-256 repos).
- Fruit 3.7.1: needs `-DCMAKE_POLICY_VERSION_MINIMUM=3.5` under CMake 4, ships no CMake/pkg-config files (found by hand), needs `-include type_traits` with libc++, and a patch for a missing move constructor (`nix/fruit-holder-move.patch`). Fruit component-function arguments must be hashable: pass pointers.
- flecs 4.2.0 needs `nix/flecs-type-name-buffer.patch`: with GCC, type names could overwrite neighbouring static variables (the patch says how; every program built with GCC, order-dependent). Check on every upgrade.
- `Xlib.h` macros break Fruit headers: code including `glfw3native.h` lives in `platform/src/glfw_native.cpp` and never includes Fruit.
- bgfx API 175 moved window handle, size and per-surface flags into `bgfx::SwapChain`; most online examples use the old API. bgfx presents a frame at the start of the *next* `bgfx::frame()` unless `BGFX_RESET_FLIP_AFTER_RENDER` is set (the renderer sets it; without it kept frames showed the previous state). Textures created with data are immutable: create updatable ones (atlas, fonts, clip table) without data.
- macOS: clang 22 for everything (GCC cannot parse Apple's Objective-C headers; one compiler keeps one libc++). Fruit/flecs need `cmakeBuildDir = "cmake-build"` (their Bazel `BUILD` file collides on a case-insensitive FS). C++ module scanning is off on Apple (the unwrapped `clang-scan-deps` lacks libc++ paths).
- GPU tests run one at a time (`RESOURCE_LOCK window`): on macOS `glfwInit` sometimes hangs when two processes start together. A skipped GPU run still counts as passed in ctest: check for `[ gpu      ] backend ...` lines. `PLUM_BGFX_RENDERER` and `PLUM_GPU_TEST_BACKENDS` select backends.
- Wayland ends a program that draws into a window before the compositor configured it, and one that shows a window already drawn into: `detail::glfwShow` waits, and tests there show their windows (`PLUM_TEST_SHOW_WINDOWS`). GLFW 3.4 needs `nix/glfw-wayland-closed-window.patch`: without it events for a closed window reach freed memory.
- Wayland, presenting with vsync: waits for ever once nobody sees the window (minimized, covered, another workspace). The renderer turns vsync off there and `Application` waits for a frame callback instead (`readyForFrame`), which needs `nix/glfw-wayland-suspended.patch` and `nix/bgfx-wayland-present.patch`: check both on every upgrade of GLFW and bgfx. A loop without `Application` has to wait itself.
- Linux/X11: composed text needs `nix/glfw-x11-preedit.patch`; `text_input_x11.cpp` compiles without it, but then accepted text is all that arrives. GLFW 3.4 also needs `nix/glfw-x11-wait-timeout.patch`: without it `glfwCreateWindow` and `glfwGetWindowFrameSize` could spin forever waiting for the window manager (one that is still starting, or never answers). Window managers also move and size windows with a delay, hidden ones too: tests poll until it is done. GPU access outside NixOS may need nixGL.
- Debug preset links `compile_commands.json` into the source root for clangd.
- Sanitizers: preset `asan` (ASan+UBSan, the `asan` lane) and `tsan` (data races, the `tsan` lane); flecs itself is uninstrumented.
- `PLUM_VERIFY_LAYOUT=1` (set for all ctest runs) re-lays out cached roots and counts mismatches; it must stay 0.

## Roadmap

Open points only, each tagged `P1` (next), `P2` or `P3`, in `docs/ROADMAP.md` (read it when choosing or planning work; finished items are deleted from it, see CLAUDE.md).

## Not verified (beyond the roadmap)

The owner tries new features by hand in the desktop sandbox on the Mac as they are added (2026-12-23); this lists what that does not cover.

- GPU tests run on Metal and, in software, on Vulkan and OpenGL 4.3 (`tools/check.sh linux`, all of them on both since 2026-12-23). On a real Linux GPU (GTX 1070: Vulkan, OpenGL, GLES) only text, boxes and images ran, earlier; GLES has not run since. No GPU tests in hosted CI.
- `precision highp` requests are unverified on hardware that honours mediump.
- Windows on monitors of different scales, an unplugged monitor, owner windows and frames during moves on a real Windows PC: only Wine with one made-up monitor (roadmap 3.1, 3.3).
- Hidden-window rendering: the GPU tests run so on X11 (an X server without a screen); the guide pictures are untried. On Wayland a hidden window cannot be drawn into at all.
- Native Wayland (`PLUM_WINDOW_SYSTEM=wayland`, 2026-12-23): its tests and the renderer's (`tools/wayland-test.sh`) pass on software Vulkan and OpenGL in sway without a screen; keyboard, pointer, clipboard, title bars (libdecor), hiding and showing a window again, and any desktop or GPU are untried. Windows on another workspace are tested there since 2026-12-27; when GNOME and KDE say `suspended`, and how smooth animation is on a real screen, is not known.
- The web site's pages (tutorial, sandbox, examples): the owner tried them in Firefox, Safari and on a phone (2026-12-26, all fine). The menu of the tutorial's versions, and the frame it runs in, came after that: only Chrome ran them, without a phone's touch. Touchpads in a browser (exact amounts, pinch) are untried by hand. The keyboard on a phone's screen, two fingers and the long press (2026-12-27) ran only in Chrome with made-up touches: what to try on a phone is in the roadmap (2.4). The paint example was driven with scripted input only, not by hand.
- The Inspector's clip in the README (2026-12-26): whether GitHub plays it shows only once the branch `media` is published (`tools/inspector-clip.sh --publish`) and the README pushed.
- Embedding (`examples/embedded`, the embedded renderer) ran on macOS (Metal) only, and never in a host whose bgfx has a render thread or draws into an sRGB or multisampled frame buffer of its own.
- The Windows build (cross-compiled on macOS, 2026-12-22) has not been run on a PC; its tests pass in Wine (`tools/check.sh windows`). Checked: it builds warning-free, the programs import only Windows' own DLLs, and `tests/package` builds against the installed package.
- Windows on ARM (2026-12-27): the tests without a window pass on a hosted ARM machine, and projects build there against the SDK (`release.yml`). The sandbox, or any window, on such a PC: nobody (roadmap 2.7).
- `release-branch.yml` (2026-12-27) has not run on GitHub; its script was tried here. The first release after 0.2 starts it.
- Direct3D 11 on Windows (after Vulkan, before OpenGL; `PLUM_BGFX_RENDERER=direct3d11`) has not run anywhere: Wine on the Mac cannot start it. The shaders compile and their stages fit together; the rest is read from bgfx's source.
- The portable Linux programs ran in Debian 12 and 13 containers only (software Vulkan, an X server without a screen): not on a PC with a GPU, a desktop, Wayland or another distribution.
- Screen readers on Windows (Narrator, NVDA, JAWS) and Linux (Orca): never heard; only test clients asked, in Wine and in a VM (roadmap 3.1).
- The macOS SDK's app bundles (2026-12-26): the packaging is tested with a small program, and the template ran from a `.dmg` built with nix's clang; with Xcode's compiler only hosted CI builds one (`tools/macos-sdk-test.sh`; passed in `release.yml`, 2026-12-27). Not tried: a downloaded one on another Mac, a certificate, notarizing.
- `ui_bench` has not run on Linux/Vulkan or the web build.
- The curve shader (strokes) and path fills ran on Metal and on software Vulkan and OpenGL; not yet in a browser (WebGL: the curve shader uses 13 attributes and 12 varyings, within GLES 3.0's minimums).
- Materials (programs' shaders, 2026-12-23) ran on Metal, on software Vulkan and OpenGL, and in Chromium on the Mac's GPU; not on real Vulkan or OpenGL drivers.
- External images (a program's own textures, 2026-12-28): Metal and the tests' software drivers only; no real video player has used them, and Direct3D 11 and phones have not shown one.
- The menu bar in a browser: that a shortcut of the program's (Ctrl+O) does not also do what the browser does with it.
- Input methods (IME) were not typed with by hand anywhere. Tests call the macOS view as an input method would, and Chrome's composition is driven by the browser test; real Japanese, Pinyin and Korean input, dead keys, the candidate list's place and Safari/Firefox are open. The Windows code (`text_input_win32.cpp`) is only compiled. On X11 `tools/xim-test.sh` types with an input method of the test's own (under Xvfb, on a Mac and in the Linux VM); IBus and Fcitx were read, not run. Try the field "input method" on the Gallery's Text page.
- Word lists (Thai, Lao, Khmer, Burmese; 2026-12-27): built and run on macOS only; that the web build, Windows and the portable Linux programs carry them is only seen from the CMake code, which is that of widget libraries. Nobody who reads these languages has looked at the breaks.
- `IUrlOpener` never opened a real address: not on any system, nor in a browser.
- File dialogs on a Linux desktop (a real portal, zenity, kdialog; only fakes were asked), on a Windows PC (tested in Wine) and by hand in a browser (Safari and Firefox not at all).
- `Application::seconds()` across a real minimize or a background browser tab was not tried by hand (unit-tested with a fake clock).

## Notes by area

What was built and why, per area, is in `docs/NOTES.md` (sections: CI and browser tests, Installed package, Licences, Platform and web, Rendering, Text, ECS: scene, input and layout, ECS: widgets, Dev mode and templates, Settings and persistence, Animation, States and bindings, Keyed lists, Accessibility, Several native windows, Performance, Sandbox, guide and examples). Read the section for the area you work in before changing it; add notes for new work there.

### Event handlers and flecs

flecs 4.2 cannot (1) create an observer for an event while that event is delivered, or (2) delete an ancestor of the entity an event is delivered on, or that entity itself through a captured handle (crashes; `self.destruct()` with the handler's `self` is deferred and fine). Inside handlers flecs also defers operations (new entities have no components yet) and hands out stage-bound entities that must not be kept. Owner's decision: `afterEvents(world, fn)` runs such work at the end of `UiSystem::update`. **On every flecs upgrade (owner request):** check whether both cases still crash (a Click observer creating 100 Click observers with 200 existing; a child's observer deleting its parent); if fixed upstream, `afterEvents` becomes optional and the guide's pitfall can go.

- World teardown: `ecs_fini` sets the quit flag, flushes pending commands and deletes roots before its fini flag, and components can be deleted before the entities whose observers run on removal. An observer that looks up a singleton then registers its component again, and flecs aborts ("conflicting symbol"). Which component goes first depends on how many are registered (seen 2026-12-21 when two more reflection types moved `LayoutCache`/`StackRanks` onto low ids). `markStackingChanged` and `markLayoutDirty` return early while `ecs_should_quit` holds; new observers doing such lookups must do the same.
- `std::uint64_t` is `flecs::entity_t`, which flecs meta describes as an entity (written as a path, cleaned up when entities go). Reflection describes keys (`TreeItem::key`, `TreeView::expanded`/`selected`) with `flecs::U64` explicitly (`reflectKeys` in `widgets/widgets_reflection.cpp`); `reflectVector<std::uint64_t>` must not be used for numbers.
