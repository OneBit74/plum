# PLUM user guide

PLUM (Portable Layout & UI Machine) is a cross-platform 2D UI engine for desktop
applications and games. This guide shows how to build an application with it: the
services, the frame loop, the ECS components (flecs) and what each of them does. For the project's history and decisions
see `HANDOFF.md`, for its roadmap `docs/ROADMAP.md`; for build details see `README.md`.

The code examples with pictures, the recipes included, come from
`docs/examples/guide_examples.cpp`: each picture is rendered from exactly the code shown
next to it, the code is compiled, and `tests/docs_examples_test.cpp` checks that the
recipes behave as described (see [Keeping this guide current](#keeping-this-guide-current)).

How the engine works inside (data structures and algorithms): [ALGORITHMS.md](ALGORITHMS.md).

## Contents

1. [Conventions](#conventions)
2. [Building and running](#building-and-running)
3. [Modules and services](#modules-and-services)
4. [Setting up an application](#setting-up-an-application)
5. [The frame loop](#the-frame-loop)
6. [Embedding in a game](#embedding-in-a-game)
7. [Component reference](#component-reference)
8. [Events](#events)
9. [Recipes](#recipes)
10. [Drawing without the ECS](#drawing-without-the-ecs)
11. [Materials: shaders of your own](#materials-shaders-of-your-own)
12. [Your own textures: video, cameras, 3D views](#your-own-textures-video-cameras-3d-views)
13. [Assets: images and fonts](#assets-images-and-fonts)
14. [Widgets in a library](#widgets-in-a-library)
15. [Dev mode and the Inspector](#dev-mode-and-the-inspector)
16. [Testing a UI](#testing-a-ui)
17. [Pitfalls](#pitfalls)

## Conventions

- **Logical pixels, origin top-left, y down.** All positions, sizes, text sizes, clips and
  pointer coordinates are logical pixels, so a UI has the same physical size on every
  screen. On HiDPI screens one logical pixel is `contentScale` physical pixels (e.g. 2);
  the renderer draws at the full physical resolution (Slug text stays sharp), and layout
  rounds to physical pixels. `IWindow::contentScale()` / `IRenderer::contentScale()`
  report the scale; `IWindow::framebufferSize()` is in physical pixels.
- **Rotation** is in radians; positive turns clockwise on screen.
- **Colors** are `glm::vec4` RGBA in [0, 1] with *straight* (not premultiplied) alpha. The
  renderer premultiplies internally; everything blends with premultiplied alpha.
- **Text size** is pixels per em (roughly the font size in pixels). Small text (below 28
  physical pixels per em, so mostly on 1x screens) is fitted to the physical pixel rows when
  it is drawn: the baseline goes to a pixel edge and the glyphs are stretched vertically, by at
  most a tenth, so that lowercase letters fill whole rows; up to 18 physical pixels stems are
  also darkened a little. Widths, layout, carets and selections do not change. Such text moves
  vertically in whole physical pixels. Scaled and turned text is not fitted, so it does not
  wobble while a zoom changes.
- **Draw order:** by `layer` (0-254 for the application; 255 is the dev tools' layer,
  [`dev::kDevLayer`](#dev-mode-and-the-inspector)), then `z`, then the kind of visual, then scene order
  (parents before children, siblings in creation order). Later draws cover earlier ones.
  At equal layer and `z` the kind wins over scene order: boxes and path strokes first,
  then text, then path fills, then images (see [`DrawOrder`](#draworder)).
- **Strings** are UTF-8 (`std::string`).
- **Includes.** `plum/plum.hpp` is all of PLUM a program usually needs. Every section below names
  the header it is about, for files that include only what they use and compile faster.

### What stays compatible

`plum/core/version.hpp` has the version (`PLUM_VERSION`, `PLUM_VERSION_STRING`), the same as
`find_package(Plum)` sees: `#if PLUM_VERSION >= PLUM_MAKE_VERSION(0, 3, 0)`. Until 1.0 a new minor
number (0.4) may change the API, a new patch number (0.3.1) does not. From that rule are left out,
and may change in any version:

- Names in a namespace `detail`, and headers the package does not install.
- `ecs/advanced.hpp` (the steps of a frame, for programs that run it by hand) and
  `dev/inspector_parts.hpp` (what the Inspector is made of, for tests).
- What is **experimental**, because it is new or has not run where it is meant to:
  [native Wayland](#wayland), [embedding](#embedding-in-a-game), [UI in a texture](#ui-in-a-texture),
  [materials](#materials-shaders-of-your-own), [textures of your own](#your-own-textures-video-cameras-3d-views),
  [template groups](#template-groups-other-versions-for-a-theme), [`UiTest`](#testing-a-ui), [linear blending](#color-blending) and Direct3D 11
  on [Windows](#windows-cross-compiled).
- New functions in the services' interfaces (`IWindow`, `IRenderer`...). Programs call these; one
  that implements an interface itself, as a test's stand-in does, may have to add to it.


## Building and running

```sh
mkdir -p .nix-profiles && nix develop --profile .nix-profiles/dev  # GCC 16 (clang 22 on macOS), CMake, all dependencies
cmake --preset debug && cmake --build --preset debug
ctest --preset debug                         # unit tests (+ GPU tests, label "gpu"; the installed package, label "package")
./build/debug/sandbox/sandbox                # the demo application: every feature
./build/debug/examples/calculator/calculator # a small complete app (see below)
./build/debug/examples/clock/clock           # another one: an analog clock
./build/debug/examples/paint/paint           # a small paint program: brush strokes, palette, brush size
./build/debug/examples/gravity/gravity       # windows that fall, stack and tip over: own components and systems
./build/debug/examples/plum/plum_fruit       # a plum drawn from boxes and paths
./build/debug/examples/todo/todo             # the to-do list of the tutorial's first part
./build/debug/examples/tasks/tasks           # the same after its second part: undo, templates, a test
./build/debug/tutorial/tutorial              # the tutorial: lessons beside running examples
./build/debug/examples/embedded/embedded     # a 3D program of its own with the UI inside it
./build/release/bench/ui_bench [rows] [frames] [static] [ui]  # frame-phase timings of a realistic screen (GPU)
./build/release/bench/template_bench                     # templates, variants and their instances (no GPU)
nix build                                    # package build, runs the non-GPU tests
```

`--profile` keeps the shell's packages from being garbage-collected (it registers a GC
root in `.nix-profiles/`, which git ignores). A plain `nix develop` works too, but an
automatic garbage collection (Determinate Nix runs one when the disk fills up) can then
delete the compiler's files while a build runs: the linker warns about missing
directories and the next `nix develop` downloads everything again. The same goes for the
other shells (`--profile .nix-profiles/web` for `.#web`).

PLUM's binary cache saves compiling bgfx, flecs, Fruit and AccessKit, and in a project that uses PLUM
also PLUM itself: see [how to set it up](../template/README.md#plums-binary-cache). It has the packages
`default` and `dev` and the default shell of each pushed commit of `main`, for the flake's three
systems.

Environment variables:

| Variable | Effect |
|---|---|
| `PLUM_BGFX_RENDERER=vulkan\|opengl\|gles\|metal\|direct3d11` | Picks the bgfx backend (default: Vulkan on Linux and Windows, Metal on macOS; where Vulkan does not start, Windows tries Direct3D 11, then OpenGL, and Linux OpenGL). A backend named here that cannot start is an error, not replaced by another one. Also used by the GPU tests. `gles` needs the GLES build below. |
| `PLUM_WINDOW_SYSTEM=x11\|wayland` | Linux: X11 (default, on a Wayland desktop through XWayland) or [native Wayland](#wayland). One that cannot start is an error, not replaced by the other. |
| `PLUM_COLOR_BLENDING=srgb\|linear` | How colors mix, whatever the program asks for; see [Color blending](#color-blending). |
| `PLUM_CONTENT_SCALE=<factor>` | Overrides the display's content scale, e.g. `2` to see the HiDPI path on an ordinary screen (the UI then appears twice as large). |
| `PLUM_ASSETS_DIR=<dir>` | Sandbox only: where `fonts/` and `images/` are found. |
| `PLUM_DEBUG_ATLAS=1` | Sandbox only: shows image atlas page 0 on a checkerboard. |

Dev mode (`PLUM_DEV_TOOLS`, on in the debug, gles, web and windows presets, off in release and
`nix build`) builds the Inspector into the program; see
[Dev mode and the Inspector](#dev-mode-and-the-inspector).

The GPU tests (`PLUM_BUILD_GPU_TESTS`, on in the debug preset) render offscreen through
the real shaders and need a GPU and a display (X11 on Linux). They run on Vulkan and OpenGL
on Linux and on Metal on macOS (`PLUM_GPU_TEST_BACKENDS`). On Linux one of them
(`WindowContentTest`) shows two windows for a moment and reads them back from the X server, to
see that a window keeps its picture while nothing is drawn into it.

### Web (WebAssembly + WebGL2)

```sh
tools/serve-web.sh            # builds, then serves http://localhost:8080/sandbox.html
tools/serve-web.sh 9000       # another port
tools/serve-web.sh --no-build # serve the last build
tools/serve-web.sh --tutorial # the tutorial instead: http://localhost:8080/tutorial.html
```

The dependencies (flecs, Fruit, FreeType, HarfBuzz, libunibreak, glm, bgfx) are built from their
pinned sources by `cmake/cross-dependencies` into `build/web/cross-dependencies/prefix` and
found there with `find_package`, as in the native build. `cmake --preset web` does this the
first time (a few minutes) and again only when a source or that project changes. To use a
prefix built elsewhere: `-DPLUM_CROSS_DEPENDENCIES_PREFIX=<prefix> -DPLUM_CROSS_DEPENDENCIES_BUILD=OFF`.

Fingers work without any code of the page's: a tap clicks, a swipe scrolls
([what scrolls a container](#what-scrolls-a-container)). A tap on a text field opens the phone's
keyboard, and it closes when the field loses the focus; the canvas keeps its size and moves up as far as the caret
needs it. In a page that shows the program in a frame (`<iframe>`) the browser alone keeps the field in view.
Two fingers zoom and pan a [canvas](#what-scrolls-a-container); the page itself is never zoomed by
fingers on the program. Of a wheel, one notch is one step (`ScrollContainer::wheelStep`); a
touchpad scrolls by the pixels the browser reports.

The page needs WebGL2. The canvas fills the browser window; logical pixels are CSS pixels and
the framebuffer has `devicePixelRatio` physical pixels per CSS pixel. Assets are packed into `sandbox.data` and appear at `/assets` in the
browser's in-memory filesystem. On the web, `Application::run` hands the loop to the browser
and does not return; Tracy is compiled out. Clipboard: browsers forbid synchronous reads, so
on the web `IClipboard::clipboardText()` is empty and pasting (Ctrl+V, or the browser menu)
arrives as typed text through the page's `paste` event; copying also writes the system
clipboard through the browser's Clipboard API (needs localhost or HTTPS). Uncaught errors are logged to the browser console
with their stack (`sandbox/web/pre.js`).

`tools/web-site.sh` puts the last web build together as PLUM's web site, in `build/web-site/plum`:
the tutorial as the first page, `sandbox/`, and `examples/` with a list of them. Pushes to `main`
publish it at <https://onebit74.github.io/plum/>, with the tutorials of the releases too
(`tools/web-tutorial-versions.sh` builds them from their tags). A menu above the tutorial chooses; first
comes the release that `template/flake.nix` names, as new projects use it, and the lessons on `main` may
need the next one.

`tools/web-smoke-test.sh [directory for the screenshots]` loads every page of that site in headless
Chromium (software WebGL2) and fails unless bgfx starts in each without uncaught errors.
`nix develop .#web --command tools/web-interaction-test.sh [screenshot.png]` drives the
sandbox in real time over Chromium's DevTools protocol (`tools/web-interaction-test.mjs`):
what needs a real page, such as a click shorter than a frame, pasting, input methods, the
page's copy for screen readers and settings after a reload. What the sandbox's controls do is
tested natively (`tests/sandbox_test.cpp`). It waits for drawn frames, not for fixed times;
`PLUM_SLOW_FRAMES=100` makes every frame 100 ms late, as on a busy machine. It finds the controls through the
`sandbox: anchor ...` lines the sandbox logs after its first frame and checks the
`sandbox: ...` lines its event handlers log, so it does not depend on pixel positions.
The same script with `tutorial` as its second argument drives the tutorial
(`tools/web-tutorial-test.mjs`): opening lessons, Back, copying code, a running example, and touch
on a page as narrow as a phone's. `tools/web-page-driver.mjs` has what both tests share.
On macOS (nixpkgs has no Chromium there) the scripts take Google Chrome from nixpkgs (unfree; into the
Nix store, nothing is installed); `CHROMIUM=<path>` names another browser. The interaction test
runs it in a background window at the screen's edge there, because headless Chrome on macOS stops
drawing frames.

Both tests draw WebGL in software (SwiftShader), the same on every machine. `PLUM_WEB_GPU=1`
draws on this machine's GPU instead (Metal on a Mac); a test then fails when the browser
quietly draws in software all the same. The `WebGL:` line of their output names what drew.

### Windows (cross-compiled)

```sh
nix develop .#windows --command bash -c 'cmake --preset windows && cmake --build --preset windows'
cmake --install build/windows --prefix ~/plum-windows   # bin/sandbox.exe with bin/assets/
```

Builds x86_64 Windows programs on Linux or macOS with llvm-mingw (clang and libc++; Windows
10 or later). The dependencies are built from their pinned sources like the web build's, into
`build/windows/cross-dependencies/prefix`. The programs need no DLLs beyond Windows' own:
copy `build/windows/sandbox/sandbox.exe` with the `assets/` directory next to it (or the
installed `bin/`) to a Windows PC. They open no console window; started from a terminal, they
print there (see `plum_program` in [Packages of your own program](#packages-of-your-own-program)).

- **Windows on ARM:** the preset `windows-arm64` (shell `.#windows-arm64`) makes ARM64 programs in the
  same way, in `build/windows-arm64`. They have not run on a PC with a window yet. `tools/windows-arm64.sh build`
  builds and packs them and checks that each needs only Windows' own DLLs. Wine runs x86_64 programs
  only here, so there is no `ctest` preset; a release's tests run on a hosted ARM machine.
- **Rendering** uses Vulkan. Where that does not start, it uses Direct3D 11, which Windows can
  also do in software ([experimental](#what-stays-compatible)), and then OpenGL 4.3.
  `PLUM_BGFX_RENDERER=direct3d11` picks Direct3D by name.
  It has not run on a real PC yet, which is why Vulkan comes first.
- **Shaders for Direct3D** need Microsoft's compiler. The engine's own are in the repository,
  compiled (`plum/render/shaders/dxbc`), so no build needs it. After a change to the engine's
  shaders, or another bgfx version, the test `d3d_shaders` fails until `tools/d3d-shaders.sh`
  has compiled them again: with nix, on a Mac or x86_64 Linux, in Wine. For shaders of your own
  see [Materials](#materials-shaders-of-your-own).
- **Assets:** a path compiled in on the build machine means nothing on another one, so the
  programs look next to themselves: `programDirectory()` (see [Assets](#assets-images-and-fonts)).
- **Not on Windows yet:** Tracy profiling, frames while a window is being
  moved or resized.
- **Tests** (`ctest --preset windows`) run in Wine, which the shell brings along and names in
  `PLUM_WINE`; on a Mac it is an Intel program and needs Rosetta
  (`softwareupdate --install-rosetta`). The GPU tests are not built.

### Linux programs for other distributions

```sh
nix develop .#linux-portable --command bash -c \
  'cmake --preset linux-portable && cmake --build --preset linux-portable && cpack --preset linux-portable'
```

What `nix build` makes runs only where nix is. The preset `linux-portable` makes x86_64
programs for Debian 12 and other distributions with glibc 2.36 or newer (Ubuntu 24.04, for
one), `linux-portable-arm64` (shell `.#linux-portable-arm64`) the same for ARM; both build on
Linux and macOS. The packages are in `build/linux-portable/packages`:

| Package | What it is |
|---|---|
| `plum-sandbox-<version>-linux-x86_64.tar.gz` | the sandbox: unpack anywhere, run `bin/plum-sandbox` |
| `plum-sandbox_<version>_amd64.deb` | the same for `apt install ./plum-sandbox_....deb` |
| `plum-sdk-<version>-linux-x86_64.tar.gz` | PLUM with its dependencies, for [other projects](#using-plum-from-another-project) |

- **Compiler:** clang with libc++ and a Debian 12 sysroot (`nix/linux-portable.nix`), not the
  dev shell's GCC. The dependencies are built from their pinned sources, as for Windows.
- **What a program needs from the system:** the C library, X11 and OpenGL; GLFW and bgfx load
  Vulkan and the other X11 libraries when they run. Everything else is inside the program.
  Graphics drivers always are the system's, so there is no fully static program.
- **Your own program:** the same packages with two CMake functions, see
  [Packages of your own program](#packages-of-your-own-program).
- **Not there yet:** native Wayland (such desktops run the programs through XWayland;
  `PLUM_WINDOW_SYSTEM=wayland` is an error in these programs), Tracy profiling.
- **Tests:** `tools/linux-portable-test.sh <preset>`, inside the shell, installs the packages
  in clean Debian 12 and 13 containers and runs the sandbox, the unit tests and the GPU tests there
  (needs podman).

### Using PLUM from another project

The build installs a CMake package (`PLUM_INSTALL`, on by default): static libraries,
headers and `PlumConfig.cmake`. The native, web, Windows, portable Linux and macOS SDK builds each install their own package;
a package fits only the platform, compiler and dependencies it was built with. Releases have SDK
archives (`plum-sdk-...`) for Linux, Windows and macOS, which work without nix; the
[template's README](../template/README.md#without-nix) has the steps for each system.

```sh
cmake --install build/release --prefix ~/opt/plum      # or: nix build (result/ is the prefix)
```

```cmake
find_package(Plum 0.3 REQUIRED)  # CMAKE_PREFIX_PATH must include the prefix
add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE Plum::plum)
```

`Plum::plum` brings everything an application needs (ECS, renderer, window, assets,
accessibility, the main loop); each module is also a target of its own, named as in the
[module table](#modules-and-services) without `plum_` (`Plum::ecs`, `Plum::render_api`, ...).
The same `Plum::` names exist inside PLUM's build, so a project that adds PLUM's source
with `add_subdirectory` or `FetchContent` links the same targets. A program that needs only a part of the UI links less, see
[Only what a program needs](#only-what-a-program-needs).

- The libraries are static, so the dependencies PLUM was built with must be found again:
  glm, GLFW 3.4, flecs, FreeType, HarfBuzz, bgfx (config packages), Fruit and libunibreak
  (found by the `Find<name>.cmake` installed with the package), and Tracy and AccessKit when PLUM was built
  with them (`PLUM_PROFILING` and `PLUM_ACCESSKIT` tell after `find_package`;
  `PLUM_DEV_TOOLS` tells whether `Plum::dev` has dev mode or only its empty stubs). The nix dev
  shell provides all of them.
- Your targets need C++26 (`Plum::core` requests `cxx_std_26`). On macOS and the web,
  `find_package(Plum)` turns the scan for C++ modules off (nix's clang and Emscripten have no
  working `clang-scan-deps`), unless you set `CMAKE_CXX_SCAN_FOR_MODULES` before it.
- PLUM's warning flags and `-Werror` stay inside its build; your code is compiled with
  your own flags.
- The web package (`cmake --install build/web --prefix ...`) also contains its
  dependencies and the accessibility JavaScript library, so one prefix is enough; your
  project uses Emscripten's toolchain (the same Emscripten version) and lists the prefix in
  `CMAKE_FIND_ROOT_PATH` (the toolchain searches only below it):
  `cmake -DCMAKE_TOOLCHAIN_FILE=<Emscripten.cmake> -DCMAKE_FIND_ROOT_PATH=<prefix> ...`.
  `Plum::plum` brings the link flags PLUM needs (`-fexceptions`, the GLFW port, the stack
  size) and `plum_add_assets` the `--preload-file`, and `plum_program`
  makes the program a page, `my_app.html` (see [Packages of your own program](#packages-of-your-own-program)).
- The Windows package (`cmake --install build/windows --prefix ...`) contains its
  dependencies too, and the toolchain file your project uses, which finds the package it is in. On
  Windows itself or elsewhere, with the same llvm-mingw release (inside `nix develop .#windows` it is
  set):
  `cmake -DCMAKE_TOOLCHAIN_FILE=<prefix>/lib/cmake/Plum/toolchains/windows-x86_64.cmake -DPLUM_LLVM_MINGW=<llvm-mingw> ...`.
  The package for Windows on ARM (`build/windows-arm64`) has `windows-arm64.cmake` instead.
- The macOS SDK (preset `macos-sdk` inside `nix develop .#macos-sdk`, then `cpack` in
  `build/macos-sdk`) contains its dependencies too. It is built with the compiler of Xcode 26.4 or
  newer (Apple's clang 21; `DEVELOPER_DIR` names another Xcode than the selected one), and a
  project needs the same, with `-DCMAKE_PREFIX_PATH=<prefix>` and no toolchain file. Programs can
  support macOS 14 and newer (`CMAKE_OSX_DEPLOYMENT_TARGET`). `tools/macos-sdk-test.sh` packs it and
  builds projects against it. It does not mix with libraries from nix, whose libc++ is another one.
- The portable Linux package (the `plum-sdk` archive) contains its dependencies too, and works
  without nix, on Debian 13 with its own packages
  (`apt install clang-22 libc++-22-dev libc++abi-22-dev cmake ninja-build libx11-dev libgl-dev`):
  `cmake -DCMAKE_CXX_COMPILER=clang++-22 -DCMAKE_PREFIX_PATH=<prefix> ...`. `Plum::plum` brings
  `-stdlib=libc++ -static-libstdc++` (libc++ inside the program); GCC and libstdc++ do not fit. A program built that way needs the
  libraries of the system it was built on; for one that runs elsewhere, use
  PLUM's toolchain file inside `nix develop .#linux-portable`:
  `cmake -DCMAKE_TOOLCHAIN_FILE=<plum>/cmake/toolchains/linux-portable.cmake -DCMAKE_FIND_ROOT_PATH=<prefix> -DCMAKE_PREFIX_PATH=<prefix> ...`.

The test `package_consumer` (label `package`) checks this: it installs the build into a
prefix inside it, then builds `tests/package` (the calculator, a small program that
shapes text and registers the ECS components, and one that links only `Plum::ui_core`) against
that prefix and runs the two small ones. `tests/package/library` in it is a program
that gets widgets, assets and notices from [libraries](#widgets-in-a-library); `widget-template/` is built and
tested as a project of its own.
`tools/web-package-test.sh` does the same for the web build (the programs run in node);
CI runs both.

`find_package(Plum)` also brings the CMake functions of this guide: `plum_add_templates`
([template files](#a-folder-of-template-files)), `plum_add_shaders`
([materials](#materials-shaders-of-your-own)), `plum_program`, `plum_add_assets`, `plum_package`,
`plum_sign_mac_app` ([a program for macOS](#a-program-for-macos)) and
`plum_widget_library` ([widgets in a library](#widgets-in-a-library)).

A ready-made starting point is the `template/` directory: a `CMakeLists.txt`, a nix `flake.nix`
(PLUM as a flake input), CMake presets, a `main.cpp` (window, a counter's
[behavior](#behaviors), F12 for the Inspector), a [template file](#template-files) for the
counter's look and a font. For a library of widgets it is `widget-template/`.
`nix flake init -t github:OneBit74/plum/release` copies it into a new project, which uses
PLUM's latest release: the branch `release` is moved when one is published, while the templates on
`main` may already need the next. Its `README.md` explains the rest. The test `package_consumer` builds it against the installed package too, and
`tools/starter-test.sh` (in CI) builds a copy of it with nix, as a new project would.

The flake has two PLUM packages for such projects: `packages.default`, and `packages.dev`
with dev tools (`PLUM_DEV_TOOLS`: the Inspector, template files followed while the program
runs). The project template's dev shell uses the second and its package the first, so the
program that is given away has no dev tools. The dev shell also prints a tip when Nix is not set up
for PLUM's binary cache.

### Messages of the engine

What the engine has to say (a font that is missing, settings that cannot be written, which graphics
API is used) goes to stderr as `source: text`. A program takes it over, first thing in `main`, with
`setMessageHandler` (`core/message.hpp`):

```cpp
plum::setMessageHandler([&log, &logMutex](const plum::Message& message) {
  if (message.level != plum::MessageLevel::Info) {  // Info, Warning, Error
    const std::scoped_lock lock(logMutex);  // messages can come from several threads
    log << message.source << ": " << message.text << '\n';
  }
});
```

The handler runs on the thread that has the message, in the middle of the engine's work: write or
keep the message (its texts are valid during the call only) and do not call the engine. Several
threads can be in it at once, hence the lock. One may still be in the old handler when
`setMessageHandler` returns, so what a handler uses must outlive the threads that send messages. An empty
handler gives the messages back to stderr. The texts are for people and may change; what a program
has to decide by, functions return.

### Packages of your own program

The project template's whole `CMakeLists.txt`:

```cmake
project(my_app VERSION 0.1.0 LANGUAGES CXX)
find_package(Plum 0.3 REQUIRED)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE Plum::plum)
plum_program(my_app ICON icon)
plum_add_templates(my_app templates)
plum_add_assets(my_app assets)
plum_package(my_app
  TITLE "My app"
  DESCRIPTION "My PLUM application"
  MAINTAINER "Your Name <you@example.com>")
```

- `plum_program(<target> [ICON <file or directory>...] [ID <id>] [WEB_PAGE <file>] [CONSOLE])` makes it a program
  with a window, as the desktop sees it. Call it before `plum_package`.
  - `ICON`: square PNG files in several sizes (16, 32, 48 and 256 are a good set) and an SVG file
    if you have one; a directory stands for all of them in it. The icon in `template/icon` is a
    stand-in (a plum, MIT-0), and the one in `logo/icon` is PLUM's logo, which is
    reserved (`logo/LICENSE.md`): use your own.
  - `ID`: the program's name for the desktop, the same in every version; by default the target's
    name in small letters with `-` for `_`. Give it to the window, so that the desktop
    finds the program's icon: `plum::WindowConfig{.title = "My app", .applicationId = PLUM_APP_ID}`.
  - **On Windows** the icon is in the `.exe` and on its windows, and no console window opens.
    `int main()` stays as it is. What the program prints still arrives: in the file or pipe it is
    redirected to, else in the terminal that started it (which does not wait for the program:
    its prompt comes back at once), else (started from Explorer) nowhere. `CONSOLE` makes a
    program for the terminal instead, with a console and waited for. A manifest makes UTF-8 the
    code page, so `std::fopen` and paths made from `char` strings take UTF-8 names (Windows 10
    1903 and later), and asks for sharp windows on every monitor.
  - **On the web** the program becomes a page, `<target>.html`, with its `.js`, `.wasm` and `.data`
    beside it: a canvas as large as the browser's window. `WEB_PAGE` names an HTML file of your own
    instead (Emscripten's shell file: `{{{ SCRIPT }}}` stands where the program goes; `cmake/PlumWebPage.html`
    is the one to start from).
  - **On Linux and macOS** see `plum_package`; elsewhere only `PLUM_APP_ID` is set.
- `plum_add_assets(<target> [<directory> [FILES <file>...]])` lets the program find its fonts
  and images on every platform: next to itself on Windows, for portable Linux programs and with
  the macOS SDK (copied when the program is linked), packed into the page's data on the web, in `<directory>` otherwise. The code uses
  `plum::programDirectory() / PLUM_APP_ASSETS_DIR` (see [Assets](#assets-images-and-fonts)).
  `FILES` takes only some files; an image brings its `name@2x.png` along. The assets of
  [widget libraries](#widgets-in-a-library) the program links come too, each library's in a directory
  of its name; without `<directory>` only those. The CMake variable `PLUM_APP_ASSETS_DIR` overrides the
  place, as the template's `flake.nix` does for its installed copy (not for a program without a
  `<directory>` and `plum_package`: a test, which runs before anything is installed).
- `plum_package(<target> [NAME <name>] [DESCRIPTION <text>] [MAINTAINER <"Name <address>">] [DEPENDS <package>...] [TITLE <text>] [CATEGORIES <category>...])`
  adds the install rules (`cmake --install`) and sets up `cpack`. Call it once per project.
  `NAME` defaults to the ID of `plum_program`; `DEPENDS` names Debian packages the
  program needs besides PLUM's. PLUM's licence and the notices of what is linked in are included (see below).
  Portable Linux programs also get a `.desktop` file and their icons, so they are in
  the desktop's menu: `TITLE` is the name shown there, `CATEGORIES` where
  ([main categories](https://specifications.freedesktop.org/menu-spec/latest/category-registry.html);
  default `Utility`). Programs made with `CONSOLE`, or without `plum_program`, get none.
  With the macOS SDK they become a [bundle](#a-program-for-macos).

`cpack` makes, in `packages/` of the build directory:

| Built with | Packages |
|---|---|
| the portable Linux package and toolchain | `my-app-0.1.0-linux-x86_64.tar.gz`, `my-app_0.1.0_amd64.deb` |
| the Windows package and toolchain | `my-app-0.1.0-windows-x86_64.zip`, or `-arm64.zip` |
| the macOS SDK | `my-app-0.1.0-macos-arm64.dmg` (`CONSOLE`: `.tar.gz`) |
| anything else | none: such a program needs the libraries of the machine that built it |

For a `.deb` for Debian 12 and newer, with the `plum-sdk` archive unpacked in `<sdk>`:

```sh
nix develop <plum>#linux-portable --command bash -c '
  cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=<plum>/cmake/toolchains/linux-portable.cmake \
    -DCMAKE_PREFIX_PATH=<sdk> -DCMAKE_FIND_ROOT_PATH=<sdk>
  cmake --build build/linux
  cd build/linux && cpack'
```

It installs a command `my-app`. Built on Debian itself (without the toolchain file), the `.deb`
asks for that Debian's C library or newer. The `.tar.gz` runs from anywhere; for the menu entry,
unpack it (without its top directory) into `~/.local`, with `~/.local/bin` in `PATH`.

#### A program for macOS

Built with the [macOS SDK](../template/README.md#without-nix), `cmake --install` and `cpack` make an
application of it, `My app.app`, called like `TITLE`. The `.dmg` shows it beside a link to the folder
Applications, to drag it there. In the build directory the program stays an ordinary file.

```sh
cmake --preset release -DCMAKE_PREFIX_PATH="$HOME/plum" -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0
cmake --build --preset release
cd build/release && cpack
```

- `CMAKE_OSX_DEPLOYMENT_TARGET` is the oldest macOS it is for. Without it that is the one it was
  built on.
- **Icon:** the PNG files of `plum_program` with 16, 32, 64, 128, 256, 512 and 1024 pixels; other
  sizes are left out. Finder shows icons large, so add 512 and 1024.
- **ID:** Apple tells programs apart by it, all over the world, so give `plum_program` one that starts
  with a domain of yours: `ID com.example.my-app` (and `NAME my-app` to `plum_package`).
- **Notices** are in the bundle, in `Contents/Resources/doc`.
- **PLUM signs nothing by itself.** An application without a signature starts on the Mac that built it. On
  another Mac, macOS checks what was downloaded and finds this one's signature incomplete (it covers the
  program, not the files beside it), so do not give it away like that.

`plum_sign_mac_app(<target> [IDENTITY <name>] [NOTARY_PROFILE <profile>])` signs it at the end of
`cmake --install` and in `cpack`, if you want that. Call it before `plum_package`. On other systems, and
without the macOS SDK, it does nothing.

- `plum_sign_mac_app(my_app)`: a complete signature that names nobody ("ad hoc"). It needs no account.
  macOS still refuses a downloaded copy at first, and its user has to allow it in System Settings,
  Privacy & Security, "Open Anyway".
- `IDENTITY`: your certificate in the keychain, from a paid membership in Apple's developer program.
- `NOTARY_PROFILE`: `cpack` also signs the `.dmg`, sends it to Apple to be checked ("notarized"), waits for
  the answer and attaches it. Then it opens without questions. `xcrun notarytool store-credentials
  <profile>` asks for the account once. `cpack` fails if Apple refuses the program.

The certificate is yours and not the project's, so take it from the command line. Empty, it signs ad hoc,
as for everybody else who builds the project:

```cmake
plum_sign_mac_app(my_app IDENTITY "${MY_APP_IDENTITY}" NOTARY_PROFILE "${MY_APP_NOTARY_PROFILE}")
plum_package(my_app TITLE "My app")
```

```sh
cmake --preset release -DMY_APP_IDENTITY="Developer ID Application: Your Name (TEAMID)" -DMY_APP_NOTARY_PROFILE=my-app
```

### Licences: giving a program away

PLUM is under the MPL-2.0: open and closed programs can use it, linked statically too, and
your own files stay under your licence. The code in this guide, `template/`, `widget-template/`, `examples/` and
`sandbox/` is under MIT-0, so copy it without a credit (not PLUM's logo, `logo/LICENSE.md`). When you give a program to others:

- tell its users where to get the source of the PLUM version in it (a link is enough while it
  works); if you changed PLUM's files, publish the changed files under the MPL-2.0;
- include the notices of the code linked into it: the libraries, what they bundle, and on some
  systems the compiler's runtime. `plum_package` does this: it installs a `THIRD_PARTY.md` with
  what is in a program for that system and with PLUM's options, the texts it names (`licenses/`)
  and PLUM's `LICENSE` into the program's `share/doc/<name>/plum` (macOS: into the bundle). FreeType's licence asks for a
  credit in the documentation; that file has it. If you pack your program another way (a web
  page, say), run `cmake --install` and take that directory along, or put its
  content where users find it, such as an "About" page;
- include the licence of each font and picture you ship. An asset list names it beside the
  font: `plum_add_assets(my_app assets FILES fonts/Inter-Regular.ttf fonts/LICENSE.txt)`;
- include the notices of libraries you add yourself. Those of
  [widget libraries](#widgets-in-a-library) `plum_package` takes along
  (`share/doc/<name>/<library>`). For others `list(APPEND PLUM_NOTICES <file>...)`
  before `plum_package` puts files beside PLUM's.

`THIRD_PARTY.md` in PLUM's source tree lists everything for all systems and says what is where.

### Compiler cache and debugger

In the dev shell the compiler runs through [ccache](https://ccache.dev), with one cache for all worktrees:
a new one takes from it what another has compiled. `ccache -s` shows how much that was, and
`CCACHE_DISABLE=1 cmake --build ...` compiles without it. A build directory configured before the shell had
ccache does not use it: configure a new one.

Debug information names files relative to the checkout. Start the debugger in its top directory, or tell it
where that is: `settings set target.source-map . <checkout>` in lldb, `set substitute-path . <checkout>` in gdb.

### Checking a commit (tools/check.sh)

```sh
tools/check.sh                 # HEAD: every lane it still needs
tools/check.sh mac linux       # only these
tools/check.sh --keep-going    # the long lanes too when tidy or mac fails
tools/check.sh --status        # what has passed
tools/check.sh --install-hook  # once per clone: the pre-push and pre-commit hooks
```

Builds and tests a commit on a Mac, without any hosted service:

| Lane | What it does |
|---|---|
| `mac` | the debug preset with all tests, the GPU tests on Metal included; fails if a GPU test skipped itself |
| `tidy` | clang-tidy (`.clang-tidy`) on the C++ files changed since `origin/main` (not `template/` and the Windows-only sources, nor those where only the licence line did); findings are errors |
| `linux` | GCC 16 and all tests in a Linux VM (ARM); the GPU tests with Vulkan in software (Mesa), the window tests with a window manager (openbox), a window read and used over AT-SPI (`tools/atspi-test.sh`), typing with an input method (`tools/xim-test.sh`), windows and the renderer on Wayland in sway without a screen (`tools/wayland-test.sh`) |
| `web` | the web build, the installed web package, the browser tests, once more with slow frames |
| `windows` | the Windows cross build and its tests in Wine |
| `portable` | the x86_64 Linux packages for other distributions, installed and tested in Debian 12 and 13 containers |
| `asan` | the tests with AddressSanitizer and UndefinedBehaviorSanitizer (preset `asan`) |
| `tsan` | the tests without a window with ThreadSanitizer, which finds data races between threads (preset `tsan`) |
| `template` | the project templates (`template/`, `widget-template/`), built with nix as a new project would |

Commands that open windows (GPU tests, `guide_images`) must not start at the same time as in
another worktree: on macOS GLFW sometimes hangs then. `tools/with-window-lock.sh <command>`
waits for its turn, as the lanes do.

A lane by itself: `tools/check.sh web` for the commit, recorded like the rest (`--force` runs
it even if it passed before, `--commit <commit>` checks another one). To try unfinished edits,
`tools/check-lane.sh web` runs the lane right here in `build/`, without a record; `linux` always
takes the last commit.

`tools/check.sh` checks the commit, not your working copy: unfinished edits do not count. `tidy`
and `mac` are quick and run first. If one of them fails, the long lanes do not start: the fix would
mostly make them run again. `--keep-going` runs them all the same. When a long lane fails, or one of
several you named, the others still run, so one check shows all problems. `portable` and `template` run
side by side, the rest one after another. Logs are in `build/check/logs`. What a lane does is in
`tools/check-lane.sh`, which hosted CI uses too.

Results are kept per content (in `.git/plum-check`): a new commit message or a change to a
Markdown file other than this guide needs no new check, and a change to files of one system only
that system's lanes and `mac`. The table in `tools/lane-files.sh` says which files those are;
what is not in it counts for every lane. After building, each lane compares the table with the
files the compiler read, and fails if one is missing. `tidy` remembers the files that passed and
looks again only at those that changed, or whose headers, checks or compiler flags did
(`tools/tidy.py`).

The `linux` and `portable` lanes need [podman](https://podman.io) (`brew install podman`). The first run makes
a podman machine of its own, `plum-linux` (4 cores, 6 GB of memory, up to 40 GB of disk), and
fills its Nix store; `podman machine rm plum-linux` removes it all. It is stopped after a check
that started it.

The pre-push hook refuses to push a commit to `main` that has not passed every lane; it builds
nothing itself, and `git push --no-verify` skips it.

The pre-commit hook looks at what is staged, in about half a second, and changes no files:

- whitespace errors and conflict markers (`git diff --check`; not in Markdown and patches);
- the format of the C++ lines you changed, by `.clang-format`. The rest of a file does not
  count, as the code was never reformatted as a whole. The hook shows the difference and the
  command that applies it. Line breaks are yours: the style sets no line length;
- shell scripts, with shellcheck.

`--install-hook` builds its programs with nix (`.#hook-tools`, linked in `.nix-profiles`), so
committing works outside the dev shell. `git commit --no-verify` skips the hook.

### Continuous integration

The workflows in `.github/workflows` run on pushes to `main`, on pull requests and on demand
(changes to Markdown only are skipped, except in the guide and the lessons, which tests read):

- `ci.yml`: `nix build` on x86_64 Linux (builds and runs the non-GPU tests) and the project
  template built with nix, then the `linux`, `web` and `windows` lanes above, here with Chromium
  and with the Windows tests in Wine. The screenshots and the Windows sandbox are uploaded as the
  artifacts `web-screenshots` and `sandbox-windows-x86_64`. When all of it passed for a push to
  `main`, the pages the browser tests ran on are published with GitHub Pages (the repository's
  settings must name "GitHub Actions" as the source of its pages).
- `ci-macos.yml`: `nix build` on Apple Silicon, the `asan` and `tsan` lanes, and `macos-sdk`: the unit tests and
  the SDK with Xcode's compiler.
- `release.yml`: for a tag `v<version>`, builds and tests the SDKs for Linux, Windows and macOS (the
  Windows ones also on Windows; the unit tests of the ARM64 one only there) and drafts a GitHub release with them, their checksums and the
  changelog's section. The tag, `version.hpp`, the changelog, the PLUM that the two templates'
  `flake.nix` name and the version in the README's links must agree: change them in the release's commit. Push that
  commit and its tag together (`git push --atomic origin main v<version>`): `ci.yml` builds the
  tutorial of the release that the templates name, and fails while its tag is missing. A person publishes the
  draft. Started by hand, it only builds.
- `release-branch.yml`: when a release is published, moves the branch `release` to its tag, from
  which `nix flake init` copies the templates (`tools/release-branch.sh <tag>`, also by hand).
- `cache.yml`: builds and tests the packages for all three systems and uploads them to the binary
  cache. Only for pushes to `main`, also when just Markdown changed (the packages are built from the
  whole repository), and for release tags, and never while the repository is private, as anyone can
  read the cache. A release's packages are pinned there (`v<version>-<system>-plum`, `-plum-dev` and
  `-shell`), so they stay when Cachix makes room; <https://app.cachix.org/api/v1/cache/plum/pin>
  lists the pins.
  `tools/cache-paths.sh <directory>` builds the same without uploading. The repository's secret
  `CACHIX_AUTH_TOKEN` may write to the cache.
- `new-project.yml`: after `cache.yml` has filled the cache for a release, and by hand: makes a project
  from the template on a clean machine of each system and fails when `nix develop` would build more
  there than the project's own shell (`tools/new-project-check.sh`; a dry run, which tries the other
  systems from any one).

Pull requests from forks run the same jobs, without secrets and with a token that can only read.
In a private repository (a private fork, say) runs use the account's Actions minutes; there the
`linux` lane and `ci-macos.yml` run only when started by hand.

### Profiling with Tracy

Native builds record [Tracy](https://github.com/wolfpld/tracy) zones (option
`PLUM_ENABLE_PROFILING`, on by default when the nix environment provides Tracy; the web
build compiles it out). The quickest start builds a release build with Tracy, starts
the program and opens the profiler connected to it:

```sh
tools/profile.sh                    # the sandbox
tools/profile.sh bench -- 200 2000  # ui_bench with its arguments
tools/profile.sh --memory           # with allocation tracking (see below)
tools/profile.sh --no-build         # use the last build
```

Builds go to `build/profile` (`build/profile-memory`). Closing the profiler stops the
program. On macOS the script sets `TRACY_DPI_SCALE=1`: Tracy 0.13 scales its UI for
Retina twice over (set the variable yourself for another size; Tracy's settings, the wrench
icon, also have a UI scale). By hand: the dev shell has the profiler GUI and the command-line capture:

```sh
./build/release/sandbox/sandbox &   # or your program, or ./build/release/bench/ui_bench
tracy                               # GUI: connect to the running program
tracy-capture -o frame.tracy -s 5   # or record 5 s to a file (open it in tracy later)
```

Profile the release preset: the debug build's timings are several times slower and
distribute differently. Tracy keeps recording until a profiler connects, so a long-running
profiled program uses more memory over time; build with `-DPLUM_ENABLE_PROFILING=OFF`
for measurements without it.

What is recorded:

- **Frames:** one frame mark per drawn frame. `Application` zones show `Poll events`,
  `Frame callback`, and the time the loop sleeps: `Frame rate limit`, `Idle (on demand)`,
  `Paused (window invisible)`.
- **UI:** `UiSystem::update` with animations, modals, `ScrollInteraction::update`,
  `detectLayoutChanges`, `Layout roots` (value: roots laid out), `Lay out root` per root
  actually laid out, `updateLayout` (value: the root's entity id, text: its name) with
  `Measure`, `Arrange` and `Second pass (wrapping text)`, `updateWidgets` with one zone per
  widget type (named after the component, value: how many) and `Set up widget`,
  `updateWorldTransforms`, `PointerInteraction::update` and picking,
  `FocusManager::update`, `updateTextFields`, `runAfterEvents`; `UiSystem::draw` →
  `submitDrawables`.
- **Text:** `Shape (cache miss)` (text: the string; cache hits are not zoned, there are
  thousands per frame) with `Bidi levels` and `HarfBuzz shape`, `Build glyph` (value: the
  code point), `wrapLines`, `Renderer::drawText`. A message marks a cleared shaped-run cache.
- **Rendering:** `Renderer::endFrame` with `uploadChangedFonts`, `DrawList::build`
  (`DrawList sort`, `DrawList vertices and footprints`), `submitFrame` → `computeDamage`
  (`mergeRects`), `submitClear`, `submitDrawList`, `present`, and `bgfx::frame` (bgfx
  renders there, including the wait for vsync; on Wayland the wait is `Waiting for the screen` in the loop). Messages mark resizes, a new canvas and
  font textures recreated larger.
- **Plots:** `Draw calls`, `Quads`, `Redrawn %`, `GPU ms`, `Font upload bytes`,
  `Atlas pages`, `Layout roots`, `Layout roots laid out`, `Scene entities`; the sandbox adds
  `Sandbox CPU %` and `Sandbox frames/s` (from its measuring thread, named
  `CPU measurement`).
- **Assets:** `ImageCache::load`, `FontCache::load` (text: the path).

Memory: configure with `-DPLUM_PROFILE_MEMORY=ON` and the sandbox and `ui_bench` report
every global `new`/`delete` to Tracy (its Memory window: allocations, leaks, call sites).
Each allocation then costs an event, so time measurements are off in such a build; memory
that libraries take from `malloc` directly (flecs, FreeType, HarfBuzz, bgfx) is not seen.
Your own program links `plum_profile_memory` for the same.

Instrumenting your own code (`plum/core/profiling.hpp`; all compile to nothing without
profiling):

| Macro | |
|---|---|
| `PLUM_ZONE_SCOPED`, `PLUM_ZONE_SCOPED_N("name")` | A zone until the end of the scope (named after the function, or given a name). One per scope: nest a block for a second. |
| `PLUM_ZONE_TEXT(text, size)`, `PLUM_ZONE_NAME(text, size)`, `PLUM_ZONE_VALUE(n)` | Text, a run-time name or a number on the scope's zone. |
| `PLUM_PLOT("name", value)` | A value over time; `PLUM_PLOT_NUMBER`, `PLUM_PLOT_PERCENT`, `PLUM_PLOT_MEMORY("name")` set its format (once). |
| `PLUM_MESSAGE_L("literal")`, `PLUM_MESSAGE(text, size)` | A message on the timeline. |
| `PLUM_FRAME_MARK`, `PLUM_FRAME_MARK_NAMED("name")` | End of a frame (the engine marks its own frames); a named mark starts a second frame set. |
| `PLUM_THREAD_NAME("name")` | Names the calling thread. |
| `plum::kProfilingEnabled` | `constexpr bool`, for work only profiling needs (`if constexpr`). |

Names passed to plots, messages (`_L`) and named frame marks must be string literals:
Tracy tells them apart by address.

### OpenGL ES on the desktop (the web shader path)

```sh
nix develop .#gles --command bash -c 'cmake --preset gles && cmake --build --preset gles && ctest --preset gles'
```

Builds the engine against bgfx compiled for OpenGL ES 3.0 only and runs the GPU tests on it:
the same ESSL shaders WebGL2 uses, on a native GPU.

## Modules and services

| Module (CMake target; `Plum::<name>` without `plum_`) | What it gives you |
|---|---|
| `plum_core` | Profiling macros (`PLUM_ZONE_SCOPED`, Tracy), `SlotMap`, `State<T>`, `UndoStack`. |
| `plum_settings` | `SettingsStore`: settings kept between runs (a file per user; `localStorage` on the web), `persistent<T>` States. |
| `plum_platform_api` / `plum_platform` | `IWindow` (events, pointer, keyboard), `IClipboard`, `IWindowSystem` (more windows); GLFW implementation. `IFileDialogs`: the system's dialogs for files and folders. `ISystemMenu`: the system's menu bar (macOS); `platform/menu.hpp`: menu items and shortcuts. `IUrlOpener`: opens a web or mail address in the user's browser. `IPageAddress`: the `#` part of the web page's address. |
| `plum_accessibility_api` / `plum_accessibility` | `IAccessibility` (screen readers) and the tree's types; AccessKit implementation (macOS, Windows, Linux) and a hidden copy of the tree in the page (web). |
| `plum_render_api` / `plum_render` | `IRenderer`: boxes, text, images, paths (curves, B-splines, strokes, fills, chains), fonts; bgfx implementation. |
| `plum_text` | Fonts (`FontFace`, `SlugFont`), shaping (HarfBuzz, `SlugFont::shape`), line breaking (libunibreak), UTF-8, text layout and editing (`TextEditor`). |
| `plum_image` | `ImageData`, image decoding, atlas packing. |
| `plum_assets` | `IImageCache`, `IFontCache`: shared, reference-counted assets; `programDirectory()`. |
| `plum_ui_core` | flecs components and systems: transforms, visuals, layout, input, focus, text fields, scrolling, themes, animation, bindings, native windows, saved view state, screen-reader trees, reflection (fields by name), undo of fields and the undo shortcuts; `UiSystem` runs them per frame. |
| `plum_widgets` | On it: `makeLabel`, `makeButton`, `makeWindow`, sliders, tabs, menus, lists, tables, trees, docking... (`ecs/widgets.hpp`, `list_view.hpp`, `table_view.hpp`, `selection.hpp`). |
| `plum_templates` | On `plum_ui_core`: templates, template files and behaviors (`ecs/templates.hpp`, `template_file.hpp`, `template_folder.hpp`, `behaviors.hpp`). |
| `plum_ecs` | The three above. |
| `plum_app` | `Application`: the main loop. |
| `plum_dev` | Dev mode: the Inspector (`plum/dev/dev_mode.hpp`), template files followed and saved while the application runs (`plum/dev/template_files.hpp`), and images and fonts followed (`plum/dev/asset_files.hpp`). Without `PLUM_DEV_TOOLS` only the headers, whose functions do nothing. |
| `plum_testing` | `UiTest` and `TestRenderer`: a UI in a test, without a window or a GPU ([testing a UI](#testing-a-ui)). Not in `Plum::plum`. |

### Only what a program needs

`plum_ecs` (and `Plum::plum`) is the whole UI. A program can link less:

| It has | It links |
|---|---|
| widgets and templates, or dev mode | `plum_ecs` |
| widgets, no templates (a game's menus: `examples/embedded`) | `plum_widgets` |
| templates of its own components, no widgets | `plum_templates` |
| only boxes, texts, text fields and scroll containers of its own | `plum_ui_core` |

```cmake
target_link_libraries(my_app PRIVATE Plum::ui_core Plum::platform Plum::render Plum::assets Plum::app)
```

The code is the same: `UiSystem ui(world, clipboard)` runs the steps of what the program links,
in the same order, and `registerReflection` describes that much. Neither widgets nor templates
need the other. Things to know:

- Link the targets through CMake (they bring the object files that tell `UiSystem` what
  is there, whatever your sources include), and do not link `Plum::plum` or `Plum::dev` beside them: those bring everything.
- The headers of all three are always there; what a program uses without linking it is an
  undefined symbol when it is linked, such as `plum::makeButton`.
- Without `plum_widgets` a control is made of components: `Interactive`, `Focusable`, `BoxVisual`
  or `Themed`, and a `Click` handler. The system's menu bar stays empty, and a
  `NativeWindow` is not shown where the system makes no windows (a browser page): windows
  inside the main one are made of widgets.

A small program without a window or renderer (`tests/core_program`), release, macOS on ARM,
stripped; flecs, FreeType and HarfBuzz are in each:

| Links | Size |
|---|---|
| `plum_ui_core` | 3.8 MB |
| `plum_templates` | 4.3 MB |
| `plum_widgets` | 5.1 MB |
| `plum_ecs` | 5.5 MB |

Services are composed with Google Fruit in one place, the *composition root* (see
`sandbox/main.cpp`). Per-entity data lives in flecs, never in services.

| Service | Fruit component | Needs |
|---|---|---|
| `IWindow`, `IClipboard` (same object: the main window), `IWindowSystem`, `IFileDialogs`, `ISystemMenu`, `IUrlOpener`, `IPageAddress` | `getWindowComponent()` | `WindowConfig` |
| `IRenderer` | `getRendererComponent()`, or `getRendererComponentWith(ColorBlending)` (see [Color blending](#color-blending)) | `IWindow` |
| `IRenderer`, `IEmbeddedRenderer` (same object) | `getEmbeddedRendererComponent()`, see [Embedding in a game](#embedding-in-a-game) | `EmbeddedRendererConfig`, a running bgfx |
| `IImageCache` | `getImageCacheComponent()` | `IRenderer`, `AssetConfig` |
| `IFontCache` | `getFontCacheComponent()` | `IRenderer`, `AssetConfig` |
| `IAccessibility` | `getAccessibilityComponent()` | `IWindow`, `WindowConfig` |
| `SettingsStore` | `getSettingsComponent()` | `SettingsConfig` |
| `Application` | (injected constructor) | `IWindow`, `IRenderer` |

`WindowConfig{title, width, height, visible, applicationId}`, `AssetConfig{root, imagesInBackground}` and
`SettingsConfig{saveBetweenRuns, application, path}` are plain structs you provide (`visible = false` opens a
hidden window, for rendering without showing anything; `applicationId` connects the windows with
the program's icon on Linux, see [Packages of your own program](#packages-of-your-own-program); see
[Settings kept between runs](#settings-kept-between-runs) for the last).

## Setting up an application

For a whole program in one short file, see `examples/calculator/main.cpp`: a calculator
with an eight-digit seven-segment display (each segment a `BoxVisual` whose color is
switched) and a num pad of `makeButton`s in a four-column grid, also usable from the keyboard (observers
on the root for typed characters and Enter/Escape). It sets up only what it
uses (a window, the renderer and fonts) and is a good starting point for a new app.
`examples/clock/main.cpp` is an analog clock: a round `BoxVisual` dial with Roman
numerals as `TextVisual`s, hands as boxes turned by `Transform2D::rotation`, the numerals
the hands point at in the accent color and the time as HH:MM:SS under the center. It
draws on demand, one frame per second (`requestFrameIn` until the next whole second).
`examples/paint/main.cpp` is a small paint program: the canvas is a `TracksPointer` entity
with `ClipsChildren`, and its `PointerHeld` observer turns each drag into a child entity
with a round-capped `PathVisual` stroke. A palette of `InteractiveColors` swatches and a
`Slider` choose the color and size of the next stroke. Clear destroys the strokes by the
ids it kept, not all children: an entity's observers are its children too.
`examples/plum/main.cpp` draws a plum from boxes and paths, no images: the fruit is a
closed cubic outline (`PathVisual` fill) shaded by translucent copies shrunk towards the
light, the shadow and shine are blurred boxes (`ShadowVisual` on a transparent circle,
squashed by `Transform2D::scale`), the crease, stem and leaf veins are strokes tapered by
width stops. Its parts carry rising `DrawOrder` z values: at equal z the renderer groups
by material, which would draw every box under every path fill.
`examples/gravity/` shows that the ECS is open to a program's own ideas: windows made with
`makeWindow` fall, stack, tip over and swing from the pointer, because they have one more
component, `Body`. `physics.cpp` defines it and the flecs systems that work on it together with
the engine's `LayoutRect` (the shape) and `Transform2D` (the place); `simulate` runs them with
`world.progress()` before `UiSystem::update`. `Weight` on anything inside a window, the engine's
slider knobs included, moves its center of mass. Windows that rest keep exactly the same
`Transform2D`, so partial redraws leave them alone, and once all rest no frame is drawn.
`dial.cpp` is a control of the program's own: a round dial whose arrow sets the direction and
strength of the gravity, by pointer or arrow keys, the same on the screen however it is turned.
`examples/embedded/` is a 3D program with a window and bgfx of its own that uses the engine for
its UI (see [Embedding in a game](#embedding-in-a-game)).
`examples/` holds such small programs; the sandbox shows every feature at once.

```cpp
fruit::Component<plum::Application, plum::IRenderer, plum::IWindow, plum::IWindowSystem,
                 plum::IClipboard, plum::IFileDialogs, plum::ISystemMenu, plum::IUrlOpener, plum::IImageCache, plum::IFontCache,
                 plum::IAccessibility, plum::SettingsStore>
getRootComponent() {
  return fruit::createComponent()
      // The main window opens where and as large as the user left it.
      .registerProvider([](plum::SettingsStore* settings) {
        return plum::restoredWindowConfig(*settings, "window/main", {.title = "My app", .width = 1280, .height = 720});
      })
      .registerProvider([] { return plum::AssetConfig{.root = plum::programDirectory() / "assets"}; })
      // Opt in: without saveBetweenRuns nothing is written (no file, no localStorage).
      .registerProvider([] { return plum::SettingsConfig{.saveBetweenRuns = true, .application = "My app"}; })
      .install(plum::getSettingsComponent)  // settings kept between runs
      .install(plum::getWindowComponent)
      .install(plum::getRendererComponent)
      .install(plum::getImageCacheComponent)
      .install(plum::getFontCacheComponent)
      .install(plum::getAccessibilityComponent);  // screen readers
}

int main() {
  fruit::Injector<plum::Application, plum::IRenderer, plum::IWindow, plum::IWindowSystem,
                  plum::IClipboard, plum::IFileDialogs, plum::ISystemMenu, plum::IUrlOpener, plum::IImageCache, plum::IFontCache,
                  plum::IAccessibility, plum::SettingsStore>
      injector(getRootComponent);
  plum::IWindow* window = injector.get<plum::IWindow*>();

  flecs::world world;  // declared after the injector, so it is destroyed first
  // Registers every UI component (scene, input, layout, focus, text fields, scrolling,
  // widgets, animation, bindings) and runs the frame in the right order.
  plum::UiSystem ui(world, injector.get<plum::IClipboard*>());
  // Work posted from other threads (UiPoster) wakes a loop sleeping between frames.
  plum::setUiWakeup(world, [window] { window->wake(); });
  // Screen readers see the UI and can operate it (nothing is built until one connects).
  ui.setAccessibility(injector.get<plum::IAccessibility*>());
  // NativeWindow entities become OS windows of their own (dialogs, tool panels).
  plum::IWindowSystem* windows = injector.get<plum::IWindowSystem*>();
  ui.setWindowSystem(windows, window);
  // Results of the system's file dialogs arrive at the start of a frame.
  ui.setFileDialogs(injector.get<plum::IFileDialogs*>());
  // On a Mac a MenuBar's menus go into the system's menu bar.
  ui.setSystemMenu(injector.get<plum::ISystemMenu*>());
  // Links open in the user's browser.
  ui.setUrlOpener(injector.get<plum::IUrlOpener*>());
  // Persistent States, Persist entities and the main window's place are saved as they
  // change (see "Settings kept between runs").
  plum::SettingsStore* settings = injector.get<plum::SettingsStore*>();
  ui.setSettings(settings, "window/main");
  // Dev mode: F12 opens the Inspector (after the window system, screen readers and
  // settings, which it shares). Compiles to nothing without PLUM_DEV_TOOLS.
  plum::dev::install(ui, {.clipboard = injector.get<plum::IClipboard*>()});
  plum::registerImageAssets(world, *injector.get<plum::IImageCache*>());
  // Text without its own font uses the default font.
  plum::registerFontAssets(world, *injector.get<plum::IFontCache*>(), "fonts/Inter-Regular.ttf");

  const flecs::entity root = world.entity("scene").set<plum::Transform2D>({});
  // ... build the scene under root (see Recipes) ...

  plum::Application* app = injector.get<plum::Application*>();
  app->setOnDemand(true);  // draw only when something changes (see "On-demand frames")
  app->setWindowSystem(windows);  // input in any window wakes the loop
  app->run([&](plum::IRenderer& renderer) {
    // The application's clock: it stops while the app is paused (see "The frame loop").
    const double seconds = app->seconds();
    ui.update(root, plum::uiInput(*window, seconds), renderer);
    // your logic: react to tags, change components (see the frame loop below)
    ui.draw(root, renderer);
    app->requestFrameIn(plum::UiSystem::nextFrameIn(world));  // when the UI needs its next frame
  });
}
```

Keep every handle (`FontHandle`, `ImageHandle`) and the flecs world inside the injector's
lifetime: they release GPU resources through the renderer.

### Wayland

**Experimental**, see [What stays compatible](#what-stays-compatible).

On Linux programs use X11, on a Wayland desktop through XWayland. `PLUM_WINDOW_SYSTEM=wayland`
makes them Wayland programs (from the nix shells and `nix build`; the portable programs are built
without). It is new and off by default:

| | |
|---|---|
| Better | Sharp text on every monitor: each window has the scale of its monitor, fractions too (1.25, 1.5), and follows when it moves to another one or the setting changes (`IWindow::contentScale()`). X11 has one scale, read at the start. |
| Windows have no place | Only the compositor knows and decides where windows are. A `position` (`WindowConfig`, `NativeWindow`) is ignored, no place is saved (one saved under X11 stays saved; sizes, maximized and full screen are kept as always), and nothing is moved back onto a screen: that is the compositor's job. |
| Tear-off tabs | A torn-off tab gets its window, where the compositor puts it. It cannot be dragged back into another window: no window knows which other one is under the pointer. Inside one window dragging and docking work as everywhere. |
| Not there | Input methods (dead keys work); `floating` windows above all others; a parent window for the system's file dialogs. |
| Hidden windows | A program goes on while a window is minimized, covered or on another workspace. When the compositor says that nobody sees a window, `isVisible()` is false, and with none left to see the program [pauses](#the-frame-loop); some compositors say so seconds late, some never, and until then it draws at most 20 frames a second. Do not draw into a window hidden with `setVisible(false)`. |
| A loop of your own | Presenting does not wait for the screen (no vsync): that would stop the program while nobody sees the window. `Application::run` waits instead. A loop of your own does it with `readyForFrame()` and `waitEvents()`, and with a limit, or it draws as fast as it can. |

`IWindowSystem::placesWindows()` tells a program whether to offer things that need places. Points
in screen coordinates (`TabDetachRequested::screenPosition`, `toScreen(entity, point)`) then only
mean something within the window they come from.

## The frame loop

`Application::run` polls window events, calls `beginFrame`, your callback, then
`endFrame`. **While the window cannot be seen it pauses:** a minimized desktop window, or
a hidden browser page (another tab, a minimized browser), gets no frames, and the desktop
loop sleeps in `IWindow::waitEvents()` until something happens instead of spinning
(`IWindow::isVisible()`; on [Wayland](#wayland) also covered windows and those on another workspace, `Application::skippedFrames()`). Wall-clock time keeps running,
but **`Application::seconds()`**, the application's clock, does not: it counts seconds since
the `Application` was made without the time paused (in a browser also any stretch of more
than `kBrowserPauseSeconds`, 0.5 s, without animation frames, as in a background tab).
Pass it to `ui.update`, and animations, caret blinking and delays continue where they were
after a pause instead of jumping ahead. `setClock(fn)` replaces the wall clock it reads
(tests).

**Several windows.** `IWindowSystem` (from `getWindowComponent()`, with the main window)
makes more OS windows: `createWindow(WindowConfig)` returns an `IWindow` (null in a browser,
where `supportsWindows()` is false), which you destroy before the injector goes.
`WindowConfig` places it (`position` in screen coordinates, `resizable`, `decorated`,
`floating`) and can make it belong to another window (`owner`: it stays above that window
and minimizes with it; not in a browser). A window opened at a `position` is kept on screen
(`keepOnScreen`, default on): with its frame inside the work area (no menu bar, Dock or
task bar) of the monitor showing most of it, else of the primary monitor, and smaller if it
does not fit; so a window restored after a monitor was unplugged, or torn off near an
edge, can be reached. It stays in reach while it is open, too: `ScreenGuard::update(window,
system)`, once per frame, moves a window onto a screen (`IWindow::moveOntoScreen`) when a
display was connected or disconnected (`IWindowSystem::monitorChanges()`; not when displays only slept), or when it was
moved or resized and its title bar (`IWindow::titleBar()`, `titleBarInReach`) lies outside
every work area; never while the user still holds it (`IWindow::isHeldByUser()`). A window
pushed partly off a screen stays there. `UiSystem` does this for the main window and every
`NativeWindow` once it has the window system; `WindowConfig::keepOnScreen = false` leaves a
window alone. `IWindowSystem::monitors()` lists the displays (`Monitor{name,
position, size, workPosition, workSize, contentScale, primary}`, screen coordinates; empty
in a browser), and `keepOnScreen(ScreenRect, monitors)` is the placement rule on its own. An `IWindow` can be moved and resized
(`screenPosition`/`setScreenPosition`, `setSize` and `setMinimumSize` in logical pixels), retitled, shown or
hidden (`setVisible`), focused, maximized and put in full screen (`isMaximized`/`setMaximized`,
`isFullscreen`/`setFullscreen`, also `WindowConfig::maximized`/`fullscreen`; macOS's full
screen is its own, animated: until it is done the window reports the requested state), and reports its close button through `takeCloseRequest()`
(it closes only when you destroy it). `requestClose()` does what a click on that button does, from
the next poll on: `takeCloseRequest()` can still refuse it; the main window's ends the main loop
(`shouldClose()`). `toWindow(screen)`/`toScreen(local)` convert between
screen coordinates (`IWindowSystem::cursorScreenPosition()`) and the window's UI space.
Where windows have no place a program knows (`IWindowSystem::placesWindows()` is false:
[Wayland](#wayland)), `screenPosition()` is (0, 0), `titleBar()` is empty, and moving a window
does nothing.
GLFW delivers every window's events in one poll: `IWindowSystem::pollEvents()` (or any
window's `pollEvents()`, the same) once per frame. `app->setWindowSystem(system)` makes
the `Application` loop poll, sleep, pause and wake for all windows. It also keeps frames
coming while the OS runs an event loop of its own inside the poll (macOS: while a window's
close button is held down, or a window is resized by its edge; Windows: while a window is
moved or resized, or its system menu is open; `pollEvents()` does not return meanwhile): the window system calls back about 60 times a second
(`IWindowSystem::setModalLoopFrame`, which the `Application` sets), and each call hands
over the input so far and runs one frame as the loop would.

Inside the callback, `UiSystem` (`ecs/ui.hpp`) runs the UI frame:

```cpp
ui.update(root, plum::uiInput(*window, seconds), renderer);  // all UI state for this frame
// your game/UI logic: react to tags (Hovered, Focused...), read LayoutRects
ui.draw(root, renderer);                                       // submit the scene
// overlays you draw yourself (visibleClip(entity), effectiveDrawOrder(entity))
```

`UiInput{pointer, events, gamepads, seconds, window}` is what the frame reacts to; `uiInput(window, seconds)`
takes the window's pointer and the events of its last poll. `window` is told where text is
typed, for [input methods](#input-methods); leave it out in tests. `seconds` is a monotonic time
(animations, caret blinking, smooth scrolling). `ui.pointer()`, `ui.focus()` and
`ui.scrolling()` give the `PointerInteraction`, `FocusManager` and `ScrollInteraction`
it drives (e.g. `ui.focus().focus(entity)`).

**When a change shows.** What you change in event handlers (`Click`, `TextSubmitted`...,
including `afterEvents` actions), in `Animated` callbacks, in functions posted from other
threads, through `State`s (see [State and bindings](#state-and-bindings)) or before
`ui.update()` is laid out and drawn in the same frame; so are widgets' popups and parts (a dropdown's list, a
context menu, a checkbox's mark) when a handler changes their component with `set` or
`modified`. What you change between `ui.update()` and `ui.draw()` is
drawn this frame with the layout from before the change (a page you just un-hid appears
with all its content at its origin, a longer label overflows), and fixed one frame later:
change components that layout reads (texts, sizes, `Hidden`, `LayoutItem`...) in a
handler or an `Animated` callback instead. Changes made in place
(`e.ensure<TextVisual>().text = ...`) are noticed by comparison; see
[Layout](#layout) for the rest.

**Layout roots are found automatically:** every `LayoutContainer` under `root` whose
parent is not a container (or that is `Floating`), unless `Hidden`, is laid out with the
renderer's viewport as the available space (`layoutRoots(root)` lists them). So each
window, popup and free-standing panel is laid out without being named. A root is sized by
its `LayoutItem` (fit = its content, grow = the viewport) or, without one, fills the
viewport. `makeWindow` gives windows a `LayoutItem`, so they fit their content.

### Threads

PLUM has one UI thread, the one that `main` runs on: windows, renderer, caches, the world, States and
handles (`ImageHandle`, `FontHandle`) belong to it. A thread may carry a copy of a State in the function
that it posts, but not read or set it; handles stay out of threads, as the last copy to go frees the
image or font. Long work goes to threads of your own, which may call:

| From any thread | |
|---|---|
| `UiPoster::post` | hands a function to the UI thread ([`UiPoster`](#other-threads-uiposter)): the way back for every result |
| `decodeImage`, `loadImage`, `makeImage` and the rest of `render/image_data.hpp` | turn a file or pixels into an `ImageData`; post that, and give it to `IImageCache::add` on the UI thread |
| `sendMessage`, `setMessageHandler` | the engine's [messages](#messages-of-the-engine) |
| `IWindow::wake` | ends `waitEvents()`, as long as the window exists; `post` does it for you |

Everything else is for the UI thread only, also where a function is `const`. Images need no thread of
yours: the image cache [loads files on its own](#assets-images-and-fonts).

**Do not let a worker wait for the UI thread.** Posted functions run at the start of an update, and
while no window is visible (minimized, a covered window on Wayland) there are no updates. A worker that
posts a question and waits for the answer waits as long, and a program that joins it at its end never
ends. Post the result and go on. The web build has no threads.

### On-demand frames

By default `Application` draws a frame every display refresh. With
`app.setOnDemand(true)` it draws only when something changes, so an idle UI costs almost
no CPU and no GPU (the sandbox: about 1% of a core and one frame per second, which it
asks for to keep its CPU line current):

- **Input:** the window had input (`IWindow::hadInput()`: keys, text, buttons, gamepads, the wheel,
  pointer motion, resize, focus, a redraw request), then `kSettleFrames` (3) more frames so
  widgets that react a frame later settle.
- **Requests:** `app.requestFrameIn(seconds)`, normally with
  `UiSystem::nextFrameIn(world)` at the end of each frame. In the ECS,
  `requestFrame(world, inSeconds)` (`ecs/frames.hpp`) asks for one; the engine does for
  what moves on its own: `Animated` callbacks and animations (`animate`) that are not paused
  and not inside a `Hidden` subtree (every frame while they move; a tween's delay asks for
  the frame it ends), children on their way to a new place (`LayoutTransition`), materials that use the time, while visible, smooth scrolling and auto-scroll, indeterminate progress bars,
  images that are loading, a sliding switch knob,
  the caret blink of a focused text field (twice a second), a tooltip's delay. Call it
  from your own code when something changes without input (a timer, a network reply);
  requests are forgotten when a frame is drawn. A `State` that changed after the frame's
  bindings ran also makes `nextFrameIn` return 0, so setting one needs no request.
- **Other threads:** `UiPoster::post` wakes a sleeping loop through the function given
  to `setUiWakeup` (normally `IWindow::wake()`, which makes the next poll report input).
- Otherwise the desktop loop sleeps in `IWindow::waitEvents()` until input (also of a
  [gamepad](#gamepads)) or the next requested frame; in a browser the animation frame does nothing.

The desktop loop also limits the frame rate (`setMaxFrameRate(focused, unfocused)`,
default 120 and 30 frames per second): vsync alone does not hold it, since macOS, for one,
stops applying vsync to windows in the background, and the loop would draw hundreds of
frames a second there. On [Wayland](#wayland) presenting does not wait for the screen; the loop
does, until the screen has taken the last picture (`IWindow::readyForFrame()`), for at most
`kFrameWaitSeconds` (0.05 s) after a frame. `drawnFrames()`, `idleFrames()` and `skippedFrames()` count what
the loop did.

A drawn frame does not always reach the GPU: with partial redraws (see "Rendering"), a frame
whose draws are the same as the last one's is not presented at all; the window keeps
showing what it showed. So input that changes nothing on screen (pointer motion over an
empty area, the settle frames) costs the CPU work of the update, but no GPU work.

`update` runs these steps, which you can also call yourself (as `ui_bench` does, to time
them). They are in `ecs/advanced.hpp`, with the `register...Components` functions `UiSystem`'s
constructor calls, and come without a compatibility promise: a later version may name, order or
cut them differently. A program that calls `update` and `draw` does not notice.

```cpp
plum::runPosted(world);                                 // 0. functions posted from other threads
plum::updateAnimations(world, seconds);                 //    Animated callbacks, animate()
plum::updateBindings(world);                            //    States -> widgets and labels
plum::restorePersisted(world, settings, root, viewport); //    with setSettings: new Persist entities
plum::updateModals(world);                              //    modals onto the top layer
pointerState = contextClicks.filter(pointerState,         //    Ctrl+click -> right click
                                    plum::shortcutStyleOf(world));  //  (Mac style)
scrolling.update(root, pointerState, focus.focused(),    // 1. wheel, scrollbars, keys,
                 events, seconds);                       //    auto-scroll, scroll-into-view
plum::updateLayout(layoutRoot, viewport, renderer);     // 2. for each layout root
plum::updateWidgets(world, renderer);                   //    widgets: knobs, handles...
                                                          //    (2 again while widgets made new parts)
                                                          //    (with setSettings: applyPendingScrolls,
                                                          //    and step 2 again if one was applied)
plum::updateLayoutTransitions(world, renderer);         //    LayoutTransition: only with updateLayoutIfChanged
                                                          //    above (and detectLayoutChanges before it)
plum::updateWorldTransforms(root);                      // 3. local -> world matrices
pointer.update(root, pointerState);                       // 4. Hovered/Pressed, Click, drags
focus.update(root, events, &pointer);                     // 5. focus, KeyInput/TextInput
plum::updateTextFields(world, pointer, pointerState, seconds, renderer);  // 6.
plum::runAfterEvents(world);                            // 7. actions handlers queued
plum::updateBindings(world);                            //    user changes -> States -> other views
plum::updateAnimationTargets(world);                    //    followed fields set by handlers:
                                                          //    shown where they were, then moving
// 8. after frames with input (keys, text, buttons, the wheel, a held button, queued
//    actions, bindings that ran) and if handlers changed what layout reads: step 2 again (layout,
//    widgets, layout... until stable), updateLayoutTransitions and updateWorldTransforms, so
//    draw() shows it
plum::updateSnapAttachments(world);                     // 9. snapped items onto their points
                                                          //    (also after each step 3)
plum::updatePathsThrough(world);                        // 10. PathThrough paths to their points
plum::savePersisted(world, settings);                   // 11. with setSettings: view state,
plum::saveWindowGeometry(*window, settings, "window/main");  //  the main window,
settings.sync();                                          //     persistent States
settings.flushIfDue(seconds);                             //     saved, the store written when due
```

and `draw` is `plum::submitDrawables(root, renderer)`. Why this order: posted work,
animations and bindings change components before anything reads them; the second bindings
pass carries what the events changed (a clicked checkbox) to its State and the State's
other views; scrolling must change offsets *before* layout so
they show in the same frame; widgets place their parts from this frame's layout; picking
needs this frame's transforms; focus needs this frame's press; text fields need focus and
keys; widgets that create parts (a rebuilt tab bar, new radio rows) get them laid out
before anything is drawn; what the handlers of steps 4-7 changed (a tab showing another
page, a new label text, a closed tab) is laid out again in step 8, or the frame would draw the old layout once (a page
never shown before would flash with all its content at its origin); drawing comes last. `renderScene(root, renderer)` is step 3 plus drawing in one call when
you need neither input nor layout.

For tools, `drawSubtree(entity, renderer, SubtreeView{transform, clip, order})` submits one
entity's subtree again somewhere else: through `transform` (applied after the world
transforms), cut to `clip` (window pixels), every visual on `order`'s layer and stack, with
a z less than `kSubtreeDepth` (1000) above `order.z` that keeps the scene's order (its
layers, stacking contexts and z). It uses the last world transforms and layout; the
ancestors' clips and a modal's backdrop are left out, nothing is drawn for a `Hidden`
entity. `drawnBounds(entity, renderer)` (`ecs/interaction.hpp`) is the upright rectangle
around what a subtree draws (each `visualArea` through its world transform; a clipping
container's content only as far as its clip; shadows not counted), for placing such a
copy. The Inspector's render view uses both.

## Embedding in a game

**Experimental**, see [What stays compatible](#what-stays-compatible).

A program that already has a window, bgfx and a main loop can use the engine for its UI
alone: `plum_ecs` (or [a part of it](#only-what-a-program-needs)), `plum_render` and `plum_assets`, without `Application` and
`plum_platform`. `examples/embedded/` does it: `game.cpp` is the program, `main.cpp` what the
UI adds. The program and the engine have to use the same bgfx library. Any of its backends will
do for the engine; on Windows, `bgfx::Init::type` left alone gives Direct3D 11, so a program
without shaders for that names another one, as the example does.

**The renderer** (`render/embedded_renderer.hpp`) gets views and a frame buffer from the
program and only submits: it never calls `bgfx::init`, `shutdown`, `reset` or `frame`.

```cpp
fruit::Component<plum::IRenderer, plum::IEmbeddedRenderer, plum::IFontCache>
getUiComponent(plum::EmbeddedRendererConfig* config) {
  return fruit::createComponent()
      .bindInstance(*config)
      .registerProvider([] { return plum::AssetConfig{.root = "assets"}; })
      .install(plum::getEmbeddedRendererComponent)
      .install(plum::getFontCacheComponent);
}

// After bgfx::init; the injector goes before bgfx::shutdown.
plum::EmbeddedRendererConfig config{.views = {.first = 50, .count = 40}, .textureViews = {.first = 0, .count = 10}};
fruit::Injector<plum::IRenderer, plum::IEmbeddedRenderer, plum::IFontCache> injector(getUiComponent, &config);
```

| `EmbeddedRendererConfig` | |
|---|---|
| `views` | `ViewRange{first, count}`: view ids that are the renderer's alone. bgfx draws views in the order of their ids: give it ids after the scene's. It needs two and one per `DrawOrder` layer used; draws beyond the range are left out, with a warning. |
| `textureViews` | The same for what is drawn into textures (`UiTexture`, `addTextureSurface`): one and one per layer used, for each that changed. With ids before those of the scene that shows them. Empty: from `views`. |
| `frameBuffer` | The `idx` of the `bgfx::FrameBufferHandle` to draw over; `kNoHandle` (default): the back buffer. |
| `contentScale` | The screen's, for what is loaded before the first frame. |

`IEmbeddedRenderer` changes the first three later (`setViews`, `setFrameBuffer`, between
`bgfx::frame()` and `endFrame()`) and gives the bgfx texture behind an image
(`textureHandle(image)`, below).

**A frame.** Once per `bgfx::frame()`, on bgfx's API thread, anywhere in the program's own:

```cpp
renderer.beginFrame({widthInPixels, heightInPixels}, contentScale);  // of the frame buffer
ui.update(root, plum::uiInput(input, seconds), renderer);
ui.draw(root, renderer);
renderer.endFrame();   // submits
input.nextFrame();
drawScene();           // before or after: the views' ids decide what is on top
bgfx::frame();
```

The UI is laid over what the frame buffer holds, every frame; what did not change in it is
not drawn again. `seconds` is any clock that only goes forward; stop it while the game is
paused, if the UI should stop too.

**Input.** `HostInput` (`platform/host_input.hpp`) collects what the program's event handlers
tell it, in logical pixels: `movePointer`, `leavePointer`, `primaryButton(down)`,
`middleButton(down)`, `secondaryPress()`, `wheel(steps)`, `dropFiles`, `setModifiers`,
`setTouch(true)` when the pointer is a finger (it then scrolls), `setSecondFinger(position)` while a second one is
down (unset: it lifted) and `cancelPrimary()` when the system takes them away, `pinch(steps)` for a zoom gesture that your windows report,
`key(key, action, place)` (see [keys and keyboard layouts](#keys-and-keyboard-layouts)), `text(codepoint)`, `composition`, and `releaseAll()` when the window loses
the focus. `nextFrame()` forgets what happened and keeps what is held.

Whose input it is, for the game's own controls:

- `ui.wantsPointer(root, pointer)`: the pointer is over a window or control, a press begun
  there is still held, or a modal is open.
- `ui.wantsText()`: the focus is in a text field, so letters are not for the game.
- `ui.pointerShape()`: what the mouse pointer looks like over the UI (see
  [`PointerCursor`](#pointercursor)), for the window you own.

**In the game's world.** A [`UiTexture`](#ui-in-a-texture) drawn on a mesh:

```cpp
const std::optional<plum::TextureSurface> drawn = ui.textureSurface(screen);
bgfx::TextureHandle texture{drawn ? embedded.textureHandle(drawn->image) : plum::kNoHandle};
```

Ask for the handle each frame, after `endFrame()`: it changes with the texture's size. The
colors are premultiplied by alpha, there are no mipmaps, and as in every bgfx render target the
bottom row is first where `bgfx::getCaps()->originBottomLeft` (OpenGL): `v` is `1 - v` there.
For the pointer say where a point of the window meets the texture; presses begun elsewhere
stay out and drags go on off the mesh:

```cpp
ui.sendInput(screen, ui.pointerOnMesh(screen, input.pointer(), [&](glm::vec2 point) -> std::optional<glm::vec2> {
  if (plum::pickTopmost(root, point).is_valid()) {
    return std::nullopt;  // the UI in front has it
  }
  const std::optional<glm::vec2> uv = rayCast(point);  // the game's own
  return uv ? std::optional{*uv * textureSize} : std::nullopt;
}));
```

**What the program has to bring.** A clipboard for copy and paste: an `IClipboard` of its own,
given to `UiSystem`. `NativeWindow`s become windows inside the frame, as there is no window
system. Screenshots are the program's (`requestScreenshot` is ignored); on OpenGL, bgfx takes
them from the frame buffer used last, so the program's last view has to be one of the window
(`bgfx::touch()` is enough). `stats()` has no GPU time, and input methods need an `IWindow` in
`UiInput::window`.

**Colors.** If the frame buffer (or the back buffer) is in an sRGB format, say so with
`EmbeddedRendererConfig::srgbFrameBuffer`, else the UI's colors are too light. The UI and the
game's picture then mix as light. How the UI's own layers mix with each other is
`EmbeddedRendererConfig::blending` (see [Color blending](#color-blending)). With
`ColorBlending::Linear` the texture behind `textureHandle` is in an sRGB format: sampling it
gives light.

## Component reference

Each component has a heading, its **kind**, the header that declares it, what it does, and
a table of its fields. Kinds:

- **data:** you add it and set its fields (`entity.set<BoxVisual>({.size = {80, 30}})`).
- **tag:** has no fields; only whether the entity has it matters (`entity.add<Interactive>()`).
- **written by X:** maintained by an engine system; read it, do not set it.
- **world singleton:** one per world, not per entity (`world.set<Theme>(...)`).

Some components bring others along (flecs `With`), so an entity needs only what it uses:
every visual (`BoxVisual`, `TextVisual`, `ImageVisual`, `BorderVisual`, `GradientVisual`,
`AtlasPageVisual`), `LayoutItem`, `LayoutContainer` and the widgets (`TextField`, `Slider`,
`Dropdown`, `ColorPicker`) add a `Transform2D`; children of a `LayoutContainer` are laid
out without a `LayoutItem` of their own (see [Layout](#layout)); and inside a
`StackingContext` the context's layer applies, so children need no `DrawOrder` layer.

Several components at once: `spawn(parent, components...)` (`plum/ecs/spawn.hpp`) makes
a child of `parent` and puts each argument on it, left to right, as `set<C>()` would (empty
types, tags, are added); `compose(entity, components...)` does the same for an existing
entity and returns it. A **bundle** is a struct derived from `plum::Bundle` whose data
members (components or bundles, declared in the struct itself) are put one by one;
`surface(color, radius)` (a `BoxVisual` with `Themed` box color and radius) and
`floatingAt(position)` (`Floating` with a `Transform2D`) are bundles that come with the
engine. `rowLayout(gap = 8)` returns the `LayoutContainer` of things beside each other on one line: a
row, centered across it. See the recipe [Composing entities](#composing-entities-spawn-and-bundles).

```cpp
spawn(panel, LayoutItem{SizeRule::grow(), SizeRule::fixed(64)},
      surface(ThemeColor::Raised, ThemeRadius::Window), ClipsChildren{});
```

How to read the field tables:

- `vec2`, `vec4`, `bvec2`, `mat3` are the `glm::` types.
- *color* is a `glm::vec4` RGBA in [0, 1] with straight alpha; "white" is `{1, 1, 1, 1}`.
- Positions and sizes are logical pixels (see [Conventions](#conventions)).
- `optional<T>` (`std::optional`) fields are unset by default; for colors, unset means "use
  the theme".
- **State** is what a widget keeps for itself: what is open, where it is scrolled, its parts. It is
  a component of its own (`Dropdown` has `DropdownState`), added with the widget, so options can
  be replaced as a whole at any time (`entity.set<Dropdown>({...})`) without losing it. Read it if
  useful, but do not set it unless the text says so.

Components by area:
[scene](#scene-and-transforms) ·
[visuals](#visuals) ·
[theme](#theme) ·
[layout](#layout) ·
[pointer](#pointer-interaction) ·
[focus](#keyboard-focus) ·
[text fields](#text-fields) ·
[scrolling](#scrolling) ·
[animation](#animation) ·
[state and bindings](#state-and-bindings) ·
[undo](#undo-and-redo) ·
[templates](#templates) ·
[behaviors](#behaviors) ·
[template files](#template-files) ·
[settings kept between runs](#settings-kept-between-runs) ·
[accessibility](#accessibility) ·
[widgets](#widgets)

### Scene and transforms

`registerSceneComponents(world)` registers these (and the visuals).

#### `Transform2D`

**data** · `ecs/components.hpp`

Placement relative to the flecs parent (`child_of`), applied as scale, then rotation,
then translation. Layout overwrites `position` of laid-out items. Adding it also gives the
entity flecs' `OrderedChildren`, so its children keep their creation order. Visuals,
layout components and widgets add it themselves; set it to place an entity by hand.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `position` | `vec2` | `{0, 0}` | Offset of the entity's origin from the parent's origin. |
| `rotation` | `float` | `0` | Radians; positive turns clockwise on screen. |
| `scale` | `vec2` | `{1, 1}` | Scale per axis. |

#### `WorldTransform2D`

**written by** `updateWorldTransforms` · `ecs/components.hpp`

| Field | Type | Default | Meaning |
|---|---|---|---|
| `matrix` | `mat3` | identity | The parent's world matrix × this entity's local transform. Entities without `Transform2D` pass the parent's matrix through. On the way to a new place ([`LayoutTransition`](#layouttransition)) it is where the entity is seen. |

`toLocal(entity, point)` (`ecs/scene.hpp`) takes a point of the window, such as `Click::position`, into the
entity's own coordinates, also when the entity is turned or scaled: from `(0, 0)` at its corner to its
`LayoutRect::size`. It returns a `std::optional`: empty for an entity scaled to nothing or not updated yet.
`seenSize(entity)` is the size to compare it with: `LayoutRect::size`, or on the way to it with a
[`LayoutTransition`](#layouttransition); empty for an entity that is not laid out.
`PointerHeld`, `Drop` and `WheelTurned` bring their point along as `local`.

#### `DrawOrder`

**data** · `ecs/components.hpp`

Draw order of this entity's own visuals (not its children's: they keep z 0 unless they
have their own, so a parent with a higher z draws over its children; see
[Pitfalls](#pitfalls)). Without it the entity draws at layer 0, z 0.

At equal layer and z (and in the same stacking context) the renderer groups quads by
material so they batch, and only then keeps scene order (parents before children,
siblings in creation order). Kinds of visual therefore draw in this order, whatever
the entities' order in the scene:

1. Boxes (`BoxVisual`, `ShadowVisual`, `GradientVisual`, `BorderVisual`), those filled by a
   shader (`MaterialVisual`) and path strokes (`PathVisual::stroke`).
2. Text, grouped by font.
3. Path fills (`PathVisual::fill`).
4. Images (`ImageVisual`, `PathImageVisual`, `ChainVisual`), grouped by texture.

Within one kind (and one font or texture) scene order holds. So a label draws over its
button's box at the same z, but a box or stroke made after a path fill still draws under
it: give the later entity a higher z when kinds overlap (`examples/plum/main.cpp` gives
each part a slightly higher z than the one before).

| Field | Type | Default | Meaning |
|---|---|---|---|
| `layer` | `uint8_t` | `0` | 0-255; higher layers draw later (in front). Inside a stacking context, the context's layer is used instead. Keep to 0-254: 255 (`dev::kDevLayer`) is where dev tools draw into the application's window. |
| `z` | `float` | `0` | Order within a layer (and within a stacking context); lower draws first. |

#### `StackingContext`

**data** · `ecs/components.hpp`

Makes the entity a window (panel, card, dialog): it and its whole subtree draw as one
unit, all in front of or all behind other contexts on the same layer. Inside, `z` orders
things as usual, and descendants use the context entity's layer. Its own area
(`LayoutRect`, else `BoxVisual`/`ImageVisual`) blocks the pointer: nothing behind it can be
hovered, pressed, dropped on or wheel-scrolled.

Contexts nest: a context inside another (sub-windows in a workspace panel) draws in front
of its parent's own content (whatever their `z`), ordered among its sibling contexts (the
ones with the same parent context) by `order`, and stays part of the parent's unit: it
moves, raises and clips with it. A press raises every context around it that has
`raiseOnPress`, each among its siblings. Its layer is the outermost context's. The wheel
over a nested window scrolls its own containers, then the containers it sits in, but not
the parent's containers it merely covers. A `Modal` is never nested: inside a window it
still orders among the outermost contexts. Popups from widgets (dropdown, context menu,
tooltip) are outermost contexts, so no panel clips them. `keepInView` applies to outermost
contexts only.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `order` | `uint16_t` | `0` | Higher draws in front of its siblings. Setting the component with `0` puts it in front of its existing siblings (new windows open on top); give a value to place it yourself, with `set` (changing it in place through `ensure` is not seen). Equal orders: the older entity is behind. |
| `raiseOnPress` | `bool` | `true` | A press anywhere inside brings it to the front of its siblings. |
| `keepInView` | `bool` | `true` | `updateWidgets` shifts an outermost window back inside the viewport when it grew or was moved past an edge (not while it is dragged, and not when its parent's `LayoutContainer` places it: layout decides there). Windows larger than the viewport keep their top-left corner in view. |

Helpers: `bringToFront(entity)` (in front of its siblings, and every context around it in
front of theirs); `stackingContextOf(entity)` (the outermost context around it);
`nearestStackingContext(entity)` (the innermost); `effectiveDrawOrder(entity)` gives layer,
stack and z, for overlays you draw yourself.

#### `Modal`

**data** · `ecs/modal.hpp`

A window that asks for a decision (adding it brings a `StackingContext`). While it is
shown (not `Hidden`), nothing drawn below it takes input: hover, presses, clicks, the
wheel, scroll keys and drop targets behind it are blocked, and a blocked press neither
raises a window nor moves focus. Focus moves to its first focusable when it opens (and back
into it if code focuses something behind it); Tab cycles inside it; keys and typed text
bubble up to the modal but not past it, so shortcuts on the root do not fire (with nothing
focused, keys go to the modal). Contexts drawn in front of it, such as a dropdown's popup
opened from inside, keep working. `updateModals(world)` (part of `UiSystem::update`) moves
every shown modal onto the highest layer any `DrawOrder` uses, so it is in front whatever
layer it was built on. The modal in front wins when several are open.

Closing is the application's job: destruct the modal (through `afterEvents`, see
[Pitfalls](#pitfalls)) or add `Hidden`, from its own buttons or from a `CloseRequested`
observer. By default Escape and outside presses close nothing. When it closes (deleted,
`Hidden`, or no longer a `Modal`), focus goes back to what was focused when it opened, if
that still exists and nothing else has taken focus since (nested modals: to the one
below).

| Field | Type | Default | Meaning |
|---|---|---|---|
| `closeOnEscape` | `bool` | `false` | An Escape nothing inside handled emits `CloseRequested{Escape}` on the modal. |
| `closeOnOutsideClick` | `bool` | `false` | A press outside the modal emits `CloseRequested{OutsideClick}` on it. |
| `dim` | `float` | `0` | Dims everything behind it: a black layer of this opacity over the whole window, drawn just below the modal (0.3 to 0.5 is usual). It is not picked: a press on it is a press outside. |

Helpers: `activeModal(root)` (the modal in front, or invalid), `blockedByModal(entity,
modal)`. See the recipe [A modal dialog](#a-modal-dialog).

#### Tags

| Tag | Header | Meaning |
|---|---|---|
| `Hidden` | `ecs/components.hpp` | The entity and its whole subtree are not drawn, picked, focused or laid out. |
| `MakesParts` | `ecs/components.hpp` | Trait on a component's entity: entities with that component get their `WidgetPart` children from the engine, which makes them again when they are missing (the widgets, `ScrollContainer`). `cloneSubtree` leaves such parts out. |
| `WidgetPart` | `ecs/components.hpp` | Set by the engine on the entities a widget or building block makes for itself (a button's label, a window's title, a dropdown's popup and rows, scrollbar tracks, the focus ring...). Tools such as the Inspector's entity tree hide them unless asked. Never on the application's own entities, also not on those it puts into a widget (tab pages). |
| `ClipsChildren{size}` | `ecs/components.hpp` | What is below the entity (not its own visuals) is clipped to its rectangle, like CSS `overflow: hidden`: its `LayoutRect` when laid out, else `size` from its origin. Rounded by its corner radii (`Themed::radius` or `BoxVisual::cornerRadii`) and exact when rotated, like a scroll container; picking and `visibleClip` follow it. The color picker's bars use it for their rounded ends. |

### Visuals

One entity may have a shadow, a box (or a material in its place), a gradient, a border, an image, a path (with its
bent image and chain), an atlas page and text at once; they draw in that order. Entities with a `LayoutRect` draw their box, gradient, border and image
filling that rect from their origin (their own `size` and `pivot` are then ignored).

<!-- guide-example: shapes -->
```cpp
// A layout root of its own: its LayoutItem (fit) sizes it to its content.
const flecs::entity row = plum::spawn(root,
                                      plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 16},
                                      plum::LayoutItem{});
// A 90 x 60 cell in the row, with the given visuals.
const auto shape = [&](auto&&... visuals) {
  return plum::spawn(row, plum::LayoutItem{plum::SizeRule::fixed(90), plum::SizeRule::fixed(60)}, visuals...);
};
const glm::vec4 blue{0.36F, 0.42F, 0.95F, 1.0F};
shape(plum::BoxVisual{.color = blue, .cornerRadii = glm::vec4{12}});                // rounded
shape(plum::BoxVisual{.color = blue, .cornerRadii = {24, 0, 24, 0}});               // two corners
shape(plum::BorderVisual{.width = 3, .color = blue, .cornerRadii = glm::vec4{8}});  // outline
shape(plum::GradientVisual{.from = blue, .to = {0.9F, 0.4F, 0.6F, 1.0F}, .cornerRadii = glm::vec4{8}});  // gradient
shape(plum::BoxVisual{.color = blue, .cornerRadii = glm::vec4{30}});                // pill
shape(plum::BoxVisual{.color = {0.95F, 0.95F, 0.97F, 1.0F}, .cornerRadii = glm::vec4{10}},
      plum::ShadowVisual{.offset = {0, 6}, .blur = 18, .color = glm::vec4{0, 0, 0, 0.8F}});  // shadow
```

<img src="images/shapes.png" width="684" alt="Rounded, outlined, gradient, pill and shadowed boxes">
<!-- /guide-example -->

#### `BoxVisual`

**data** · `ecs/components.hpp`

A filled rectangle, optionally with rounded corners. Edges are antialiased, also when
rotated or scaled. Picking leaves rounded-off corners out.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `size` | `vec2` | `{0, 0}` | Width and height (ignored when laid out). |
| `color` | color | white | Fill. Replaced by `InteractiveColors` or `Themed::box` when the entity has them. Alpha 0 draws no fill. |
| `pivot` | `vec2` | `{0.5, 0.5}` | Point of the box that sits on the entity's origin, as a fraction of its size: `{0, 0}` top-left, `{0.5, 0.5}` center, `{1, 1}` bottom-right. Rotation and scale turn around it. |
| `cornerRadii` | `CornerRadii` (`vec4`) | `{0, 0, 0, 0}` | Radii of the top-left, top-right, bottom-right and bottom-left corners. `glm::vec4{8}` rounds all four, `{8, 8, 0, 0}` only the top. Radii too large for the box shrink together, as in CSS: `glm::vec4{height / 2}` makes a pill, a square with half its side a circle. Replaced by `Themed::radius` when set. |

#### `MaterialVisual`

**data** · `ecs/components.hpp`

A shader of your own fills the entity's box instead of one color (see
[Materials: shaders of your own](#materials-shaders-of-your-own) and the
[recipe](#a-shader-of-your-own)). Adding it adds a `BoxVisual`, which says everything else: size
or `LayoutRect`, pivot, corners, the color the shader gets (with `InteractiveColors` and
`Themed`), and what the pointer hits. Unlike a plain box it is drawn also when the color's alpha
is 0. Shadow, gradient, border, clips and draw order are as for any box.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `material` | `std::string` | empty | The shader's name: its file's, without `.sc`. Empty: a plain box. A name `registerMaterials` was not given shows a magenta/black checkerboard and is reported once. |
| `p0`, `p1`, `p2`, `p3` | `vec4` | `{0, 0, 0, 0}` | Parameters; what they mean is up to the shader. After changing one in place: `entity.modified<MaterialVisual>()`. |
| `imagePath`, `image` | | empty | An image for the shader (path or handle, as in `ImageVisual`). |

It can be edited in the Inspector and written in template files like the others.

#### `ShadowVisual`

**data** · `ecs/components.hpp`

A soft shadow under the entity's box: a blurred copy of its `LayoutRect` (else `BoxVisual`)
with the same corners, drawn before the box. Not hit by the pointer. Across straight
edges the fade is an exact Gaussian; around corners it is approximated (the distance to the
rounded shape is blurred, which is a little fuller outside corners than a true blur).
`makeWindow` and dropdown popups have one.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `offset` | `vec2` | `{0, 4}` | Moves the shadow; positive y is down. |
| `blur` | `float` | `16` | Blur radius in pixels, as in CSS `box-shadow` (Gaussian standard deviation blur / 2). |
| `spread` | `float` | `0` | Grows (or, negative, shrinks) the shadow on every side; rounded corners grow with it. |
| `color` | `optional<vec4>` | unset | Unset: the theme's `Shadow` color. |

#### `GradientVisual`

**data** · `ecs/components.hpp`

A linear gradient filling the `LayoutRect` (or `size` from the origin). Layer two for
two-axis effects: the color picker's field is white→hue under transparent→black.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `from` | color | white | Color at the left edge (top edge when `vertical`). |
| `to` | color | opaque black | Color at the right edge (bottom edge when `vertical`). |
| `vertical` | `bool` | `false` | Top to bottom instead of left to right. |
| `size` | `vec2` | `{0, 0}` | Used when not laid out; the gradient spans from the origin. |
| `cornerRadii` | `optional<CornerRadii>` | unset | Unset: the entity's `BoxVisual::cornerRadii`. |

#### `BorderVisual`

**data** · `ecs/components.hpp`

An outline inside the `LayoutRect` (or `size` from the origin). With a `BoxVisual` of the
same rectangle (and no gradient between them) both draw as one quad.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `size` | `vec2` | `{0, 0}` | Used when not laid out; the border spans from the origin. |
| `width` | `float` | `1` | Thickness, measured inward from the edge. |
| `color` | color | white | Replaced by `Themed::border` when set. |
| `cornerRadii` | `optional<CornerRadii>` | unset | Unset: the entity's `BoxVisual::cornerRadii`. |

#### `ImageVisual`

**data** · `ecs/components.hpp`

An image stretched over a rectangle. The component holds a share of the image, so
destroying the entity or replacing the component releases it.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `path` | `std::string` | empty | Asset path, loaded through the image cache (`registerImageAssets`) whenever the component is set. A missing file shows a magenta/black placeholder, one that is still [loading](#assets-images-and-fonts) nothing. |
| `image` | `ImageHandle` | empty | The image itself; used when `path` is empty (filled in from `path` otherwise). |
| `size` | `vec2` | `{0, 0}` | Drawn size; zero becomes the image's own size, one logical pixel per pixel of the file (half that for a `name@2x.png`, see [Assets](#assets-images-and-fonts)). Ignored when laid out. |
| `tint` | color | white | Multiplied with the image. |
| `pivot` | `vec2` | `{0.5, 0.5}` | As in `BoxVisual`. |
| `uv` | `vec4` | `{0, 0, 1, 1}` | Source region: left, top, right, bottom, in [0, 1] (for copies of it see `repeatX`). |
| `slices` | `vec4` | `{0, 0, 0, 0}` | Nine-slice borders of the source region: left, top, right, bottom, in the image's logical pixels. They keep their size at the rectangle's sides (corners never stretch, sides only along their length) while the middle stretches both ways, for frames, buttons and speech bubbles of any size. Borders with no room shrink, all by the same factor. |
| `repeatX`, `repeatY` | `ImageRepeat` | `Stretch` | How the part between the `slices` fills its place, across and down: `Stretch` one copy, `Repeat` copies in their own size from the middle outwards (the outer two are cut off), `Round` a whole number of copies, a little shorter or longer to fit. For patterned borders and backgrounds. Without `slices` the whole region repeats. |
| `cornerRadii` | `CornerRadii` | `{0, 0, 0, 0}` | Rounds the image's own corners (avatars, pictures in cards): top-left, top-right, bottom-right, bottom-left; `CornerRadii{r}` for all four, at least half its size for a circle. Picking leaves the cut-off corners out. |

Every copy of a repeated image is a quad of its own, so give patterns a tile of a useful size (say 16 pixels
and more, not 2): more than 512 copies along an axis are drawn as one stretched copy, and so is
a middle of more than 4096. `Repeat` keeps the pixels of the file as they are where the image is not scaled
or turned; elsewhere a copy leaves up to a pixel out at its edges (more where the image is drawn less
than half as large), so that no line shows between two of them.

`cornerRadii` are the image's alone: they follow neither a `BoxVisual` nor `Themed::radius`. An entity
without a `BoxVisual` has its image's corners for its border, shadow, focus ring, picking and children
it clips. The border lies under the image; for a ring around an avatar make the image a child, smaller by
the ring's width, or put the border on a child in front (`DrawOrder::z`). A rounded image counts as one
level of the up to 8 nested rounded or turned clips.

`slices` count in the pixels of `name.png` also where `name@2x.png` is drawn. Layout does not
know them: give the container a padding that keeps its content off the borders, and content in
front of the image a higher `DrawOrder::z` (images draw over text and boxes of the same z).
With `IRenderer::drawImage` they are `Image::slices` (`repeatX` and `repeatY` have the same names there), with the image's logical size in
`Image::sourceSize` if it is not its size in pixels.

#### `TextVisual`

**data** · `ecs/components.hpp`

A text. The pen starts on the baseline at the entity's origin; laid out, the first
baseline sits below the rect's top-left corner. Holds its font alive.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `fontPath` | `std::string` | empty | Font file, loaded through the font cache (`registerFontAssets`) whenever the component is set. |
| `font` | `FontHandle` | empty | Font used when `fontPath` is empty. With neither, the default font given to `registerFontAssets`. |
| `text` | `std::string` | empty | UTF-8; `\n` breaks lines. |
| `size` | `float` | `16` | Pixels per em (roughly the font size in pixels). |
| `color` | color | white | Replaced by `Themed::text` when set. |
| `features` | `std::string` | empty | OpenType features, comma-separated: `"tnum"` (equal-width digits), `"-calt"` (no contextual alternates), `"ss01"`... |
| `align` | `TextAlign` | `Start` | `Start`, `Left`, `Center`, `Right`, `End`. `Start`/`End` follow the paragraph direction, so right-to-left text aligns right by default. Places each line inside the `LayoutRect`, or around the pen when not laid out. |
| `direction` | `TextDirection` | `Auto` | Of its paragraphs: `Auto` (their first letter's), `LeftToRight` or `RightToLeft`; see [Paragraph direction](#paragraph-direction). |
| `wrap` | `bool` | `false` | Laid out only: breaks lines at the rect's width, [where the text allows it](#line-breaking). Layout then gives the text the height of its lines and lets it narrow down to its widest word. |
| `spans` | `std::vector<TextSpan>` | empty | Parts with their own color, underline or font, see below. |

A `TextSpan` gives a part of the text its own look; the text still wraps as one paragraph:

```cpp
label.set<TextVisual>({.text = "Press Save to keep it", .wrap = true,
                       .spans = {{.begin = 6, .end = 10, .role = ThemeColor::Accent, .underline = true}}});
```

| Field | Type | Default | Meaning |
|---|---|---|---|
| `begin`, `end` | `std::uint32_t` | `0` | The part: bytes of `text`, `end` not included. What lies past the text is left out. |
| `color` | optional color | unset | The part's color; unset, the text's. |
| `role` | optional `ThemeColor` | unset | A color of the theme instead of `color`; follows a theme change. |
| `underline` | `bool` | `false` | A line under the part, in the part's color. |
| `fontPath` | `std::string` | empty | The part's font file, loaded like the text's. |
| `font` | `FontHandle` | empty | The part's font when `fontPath` is empty. With neither, the text's font. |
| `url` | `std::string` | empty | Makes the part a [link](#links). `linkSpan(begin, end, url)` also gives it a link's look. |

Where spans overlap, the last one that sets a color counts, and the last one that sets a font.
Colors and underlines change neither the size of the text nor its shaping: a ligature has the
color of its first character. A part in another font has the text's `size`; characters its
font lacks come from the text's font. No line ends where only the font changes, and all lines
are as high as the highest font needs. Bold and italic are fonts of their own.

`textOffsetAt(entity, point)` (`ecs/scene.hpp`) gives the character under a window point, as the
byte offset where it starts, or nothing beside the text: with `Click::position` it tells which
span was clicked. The other way round, `textAreas(entity, begin, end)` gives the rectangles a
part of the text covers, as `TextArea{min, size}` in the entity's own coordinates: one per line,
and more where left-to-right and right-to-left words meet in the part. Without `begin` and `end`
it is all of the text. Floating children there mark a word or stand beside it:

```cpp
for (const plum::TextArea& area : plum::textAreas(label, from, to)) {
  plum::spawn(label, plum::floatingAt(area.min),
              plum::BoxVisual{.size = area.size, .color = {1, 0.8F, 0.2F, 0.3F}, .pivot = {0, 0}});
}
```

Both use the text as it was last laid out, so call them from a handler or after the frame's update,
again after the text or its width changed.

An `Interactive` text takes the pointer within its `LayoutRect`; one that is not laid out within
the block of its lines, turned and scaled as it is.

Changing `text` leaves the spans where they are, so set both. After changing spans or
`fontPath` in place, call `entity.modified<TextVisual>()`: that loads fonts and makes links. Without the ECS, `Text::colors`
and `Text::fonts` do the same for one `drawText`.

#### `PathVisual`

**data** · `ecs/components.hpp`

A `Path` (lines, Beziers, B-splines, circles; see [Drawing without the
ECS](#drawing-without-the-ecs)) drawn in the entity's own coordinates, from its origin (a
laid-out entity's top-left corner). Laid out, it takes the room from there to the far end of
its control points plus half its stroke (what lies left of or above the origin has none); images
along it do not count. A fixed size is kept even when the path reaches further, unlike with
text and images. Replace the component (`set`) to change the path.

On an `Interactive` entity without a `LayoutRect`, box or image, the path takes the pointer
where it is drawn, turned and scaled as it is: a wire can be clicked, and what lies within its
bounds but beside it can be, too. The inside of a `fill` counts whatever its color (a
transparent one makes the whole inside of an outline react), and so does the stroke with its
widths, joins and caps, the gaps between dashes included. A thin stroke is taken at least 6
window pixels across. A `PathImageVisual` or `ChainVisual` on the path counts as wide as its
images. With a box or a layout, that rectangle counts instead.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `path` | `Path` | empty | The geometry, in pixels of the entity. |
| `fill` | optional color | none | Fills the inside (nonzero winding; open subpaths are closed). |
| `stroke` | optional `Stroke` | none | Draws the outline over the fill: width, color, caps, joins, dashes, color and width stops. |

#### `PathThrough`

**data** · `ecs/components.hpp`

Keeps the entity's `PathVisual` running through other entities: wire ends, handles,
sockets. Every frame, after world transforms and snap attachments, the origins of
`points` are taken into this entity's own coordinates (so the points may sit anywhere in
the scene, under any parents); when one differs from the last frame, `build` makes the new
`PathVisual` from them. The path therefore follows its points however they move: dragged,
snapped, set by code, animated, or carried by a moved ancestor. A frame where nothing
moved costs one comparison per point, and nothing is redrawn.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `points` | `std::vector<flecs::entity>` | empty | The entities the path runs through, in order. |
| `build` | `std::function<PathVisual(std::span<const glm::vec2>)>` | empty | Makes the path from one position per point, in this entity's coordinates. |
| `last` | `std::vector<glm::vec2>` | empty | The positions of the last build, written by the engine. Clear it to rebuild when `build` reads something else that changed (a style, an animated offset). |

While a point is deleted or has no transform, the entity has no `PathVisual` (`build` never
sees a missing point). `updatePathsThrough(world)` does the work; `UiSystem::update` runs
it after the frame's last snap attachments.

#### `PathImageVisual`

**data** · `ecs/components.hpp`

An image bent along the entity's `PathVisual` path (a rope, a road), drawn over it: the
image's x axis runs along the path, its top on the left of the direction of travel.
Holds a share of its image.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `imagePath` | `std::string` | empty | Asset path, loaded through the image cache whenever the component is set. |
| `image` | `ImageHandle` | empty | The image, when `imagePath` is empty. |
| `width` | `float` | `8` | Across the path. |
| `repeat` | `float` | `0` | Path length one copy covers; 0 keeps the image's aspect ratio, negative stretches one copy over each subpath. |
| `offset` | `float` | `0` | Scrolls the image along the path. |
| `tint` | color | white | Multiplied with the image. |

#### `ChainVisual`

**data** · `ecs/components.hpp`

Images placed along the entity's `PathVisual` path (`placeAlongPath`): chain links,
beads, arrows. Holds a share of its images.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `imagePath`, `image` | | empty | The image at every item (path or handle, as in `PathImageVisual`). |
| `alternatePath`, `alternate` | | empty | When given, the image at every odd item (chain links seen edge-on). |
| `size` | `vec2` | `{8, 8}` | Each image's size; its x axis points along the path. |
| `along` | `AlongPath` | spacing 10 | `spacing`, `offset` (animate it to move the items), `fitClosed`, `chord` (links on the chords, touching). |
| `tint` | color | white | Multiplied with the images. |

#### `AtlasPageVisual`

**data** · `ecs/components.hpp`

Debugging aid: a whole image atlas page drawn as a square, top-left corner at the entity's
origin (through `IRenderer::debugDrawAtlasPage`). Only the translation of the entity's
world transform applies (no rotation or scale); it draws at z 1 of its layer and is not
clipped. The sandbox shows page 0 with `PLUM_DEBUG_ATLAS=1`.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `page` | `uint32_t` | `0` | Atlas page index (`IRenderer::stats().imagePages` pages exist). |
| `size` | `float` | `512` | Side of the square, in pixels (pages are 2048 texels). |

#### `InteractiveColors`

**data** · `ecs/components.hpp`

Box colors by state for an `Interactive` entity, used instead of `BoxVisual::color`. The
scene draws the first that applies, top to bottom:

| Field | Type | Default | Used while |
|---|---|---|---|
| `dragging` | color | white | the entity is `BeingDragged`. |
| `dropTarget` | color | white | a droppable drag hovers it (`DropHovered`). |
| `pressed` | color | white | it is `Pressed`. |
| `hovered` | color | white | it is `Hovered`. |
| `normal` | color | white | none of the above. |

`InteractiveColors::fromBase(base, accent)` derives a set from one color: lighter when
hovered, darker when pressed, tinted towards `accent` as a drop target, translucent while
dragged.

### Theme

`ecs/theme.hpp`. Colors and corner radii by role, so one switch restyles everything.

#### `Theme`

**world singleton** · `ecs/theme.hpp`

The palette. `Theme::dark()` (used when the world has none) and `Theme::light()` are
complete themes; start from one of them and change roles with `set`. `themeOf(world)`
returns the current one.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `colors` | array of color, one per `ThemeColor` | all zero (use `dark()`/`light()`) | Read with `theme[role]`, write with `theme.set(role, color)`. |
| `textSize` | `float` | `15` | Body text, pixels per em. |
| `smallTextSize` | `float` | `13` | Secondary text. |
| `titleTextSize` | `float` | `19` | Window titles. |
| `windowRadius` | `float` | `10` | Corner radius of the `Window` role; `0` for square windows. |
| `controlRadius` | `float` | `5` | Corner radius of the `Control` role; `0` for square controls. |

`theme.radius(role)` returns the radius of a `ThemeRadius` role. Text sizes reach widgets when
they are made; those already there keep theirs.

The `ThemeColor` roles:

| Role | Used for |
|---|---|
| `Window` | Window and panel backgrounds. |
| `Surface` | Areas inside windows: list rows, popups. |
| `Raised` | Controls: buttons, dropdowns. |
| `Field` | Input areas: text fields, slider tracks. |
| `Border` | Outlines, separators, grips. |
| `Text` | Body text. |
| `TextDim` | Secondary text, placeholders. |
| `TextOnAccent` | Text on accent-colored backgrounds. |
| `Accent` | Primary actions, highlights, slider knobs. |
| `Selection` | Selected text. |
| `Focus` | The focus ring. |
| `Scrollbar` | Scrollbar thumbs. |
| `Danger` | Destructive actions, errors. |
| `Shadow` | Shadows (`ShadowVisual`) under windows and popups. |

The `ThemeRadius` roles:

| Role | Radius | Used for |
|---|---|---|
| `Window` | `windowRadius` | Windows, panels, popups. |
| `Control` | `controlRadius` | Buttons, fields, dropdowns, list rows. |
| `Round` | fully round | Pills and circles: slider tracks and knobs, markers. |

#### `Themes`

**world singleton** · `ecs/themes.hpp`

The named themes to choose from, there from the start with "Dark" and "Light". `Theme` stays
what everything is drawn with; using a named theme puts its values there.

```cpp
plum::Theme ocean = plum::Theme::dark();
ocean.set(plum::ThemeColor::Accent, {0.1F, 0.5F, 0.7F, 1.0F});
plum::setTheme(world, "Ocean", ocean);  // adds it
plum::keepThemes(world, settings);      // changes and the choice come back in the next run
plum::useTheme(world, "Ocean");         // everything themed follows
```

| Field | Type | Default | Meaning |
|---|---|---|---|
| `list` | `vector<NamedTheme>` (`name`, `theme`, `templateGroups`) | Dark, Light | The themes, in the order they are offered; names are unique. |
| `used` | `string` | `"Dark"` | The name last used. |

| Function | Meaning |
|---|---|
| `themesOf(world)`, `findTheme(world, name)` | The `Themes`; a theme's values, null when there is none. |
| `currentTheme(world)` | The name of the shown theme (the one last used, or another with the same values); empty when the application set a `Theme` that is none of them. |
| `setTheme(world, name, theme)` | Adds a theme or gives it new values; the world follows when it is the shown one. |
| `useTheme(world, name)` | Shows it. |
| `setThemeTemplateGroups(world, name, groups)` | The [template groups](#template-groups-other-versions-for-a-theme) enabled while the theme is used, by name; for themes that change how things are built. |
| `changeCurrentTheme(world, theme)` | Changes what is shown, and the named theme it is, if it is one. |
| `renameTheme(world, name, to)`, `removeTheme(world, name)` | False for a taken or missing name, and for removing the last theme. Removing the shown one shows the next. |
| `keepThemes(world, store, key)` | Applies the themes saved in the `SettingsStore`, then saves every change. Call it once, after adding your own themes: those are the baseline, and unchanged ones are not saved, so new values in the code show up. Themes of the code that were removed or renamed are there again in the next run. |

To follow changes (a list of themes in a menu), observe the component:
`world.observer<const plum::Themes>().event(flecs::OnSet).each(...)`. The Inspector's *Theme*
tab edits these themes and their template groups ([Dev mode](#dev-mode-and-the-inspector)).

#### `Themed`

**data** · `ecs/theme.hpp`

Takes the entity's colors and corner radius from theme roles. They are resolved when
drawing, so `world.set<Theme>(...)` restyles everything at once.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `box` | `optional<ThemeColor>` | unset | Role for the `BoxVisual` color. |
| `text` | `optional<ThemeColor>` | unset | Role for the `TextVisual` color. |
| `border` | `optional<ThemeColor>` | unset | Role for the `BorderVisual` color. |
| `interactive` | `bool` | `false` | Box color by state (hover, press, drop, drag), derived from the `box` role like `InteractiveColors::fromBase` with the theme's `Accent`. |
| `radius` | `optional<ThemeRadius>` | unset | Role for all four corners, instead of `BoxVisual::cornerRadii`; the border and gradient follow unless they have their own radii. Picking and the focus ring use it too. |
| `image` | `optional<ThemeColor>` | unset | Role for the `ImageVisual`'s `tint`: a white icon gets the theme's color. |

`cornerRadiiOf(entity)` gives the radii an entity's box is drawn with (theme role, else
`BoxVisual::cornerRadii`); without a box, those of its rounded image (`ImageVisual::cornerRadii`).

Engine parts use the theme unless given colors: text fields (`Text`, `TextDim`,
`Selection`), scrollbars (`Scrollbar`), the focus ring (`Focus`), and the widgets (dropdown:
`Raised`, `Surface`, `Accent`, `Text`; slider: `Field`, `Accent`; resize handle: `Border`).
Their color fields are `optional`: set one to override the theme for that part.

<!-- guide-example: light-theme -->
```cpp
world.set<plum::Theme>(plum::Theme::light());
const flecs::entity window =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .gap = 8, .title = "Light theme"});
plum::spawn(window, plum::TextField{.placeholder = "Search"});
plum::spawn(window, plum::ToggleSwitch{.on = true, .label = "Notifications"});
plum::makeButton(window, "Apply", {.role = plum::ThemeColor::Accent});
```

<img src="images/light-theme.png" width="324" alt="Controls in the light theme">
<!-- /guide-example -->

Widget parts are rounded by radius role: the dropdown control and its rows `Control`, its
popup `Window`, slider tracks and knobs `Round`, the color picker's field, swatch and hex
field `Control` and its markers `Round`. A part whose `BoxVisual` already has radii keeps
them. The resize grip rounds only its bottom-right corner, like its target's, so it does
not poke out of a rounded window. A text field without a box of its own gets one in the
`Field` color with `Control` corners.

### Layout

`ecs/layout.hpp`. Flexbox-like: containers arrange their items in a row or a column.
`UiSystem::update` lays out every layout root (see [The frame loop](#the-frame-loop));
`updateLayout(root, available, renderer)` lays out one by hand. It needs a
`LayoutContainer` on `root`, and without a `LayoutItem` the root is exactly `available`.

**Layouts are reused.** `UiSystem` lays a root out again only when something it reads
changed since the last time: a value (sizing rules, text and its size, font, features and
wrapping, image sizes, text field placeholders, rows and padding, scroll offsets), the
children it arranges (added, removed, reordered with `placeBefore`/`placeAfter`, `Hidden`,
`Floating`, dragged), the available size or the display scale. Values are compared with
copies of what the last layout read (`detectLayoutChanges`), so changes made in place
(`entity.ensure<TextVisual>().text = ...`, no `modified()`) are seen too; each frame then
costs a comparison instead of a layout. Within a root only the way from the root to the
change is laid out again, and what gets another size because of it; the results of other
subtrees are kept (a label changing on a 200-row screen: about 0.04 ms instead of 1.8 ms).
Other changes layout depends on call `markLayoutDirty(entity)` with the entity that
changed (its siblings are not looked at); `updateLayoutIfChanged` is the cached form of
`updateLayout`, which always lays out everything. Positions layout writes stay until the
item's container is laid out again: move laid-out items through their sizing rules, not their `Transform2D`.
With a [`LayoutTransition`](#layouttransition) on the container they ease to their new places and sizes.
`LayoutCacheStats` (world singleton) counts roots laid out and reused, and the entities
`measured` and `arranged` in them; with `verify` (or `PLUM_VERIFY_LAYOUT=1`, which the
tests use) every reused or partly reused layout is compared with one from scratch and a difference is printed as `layout cache: stale ...`.

#### `LayoutContainer`

**data** · `ecs/layout.hpp`

Arranges its children in creation order: every child with a `Transform2D` (which visuals,
layout components and widgets bring along), with or without a `LayoutItem`. `Floating`
children keep their own transforms; `Hidden` ones take no space. `isLayoutItem(child)`
tells which children take part.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `direction` | `LayoutDirection` | `Column` | `Row` (left to right) or `Column` (top to bottom). |
| `padding` | `vec4` | `{0, 0, 0, 0}` | Space inside the edges: left, top, right, bottom. |
| `gap` | `float` | `0` | Space between neighboring items. |
| `align` | `LayoutAlign` | `Start` | Placement across the direction: `Start`, `Center`, `End`, or `Stretch` (items fill the container across, except those with a `fixed` size on that axis). |
| `justify` | `LayoutJustify` | `Start` | Placement along the direction when nothing grows: `Start`, `Center`, `End`, `SpaceBetween`. Items with `pushToEnd` take precedence. |
| `wrap` | `bool` | `false` | Items that do not fit along the direction start a new line (CSS `flex-wrap: wrap`): a row continues below, a column to the right. Lines are `gap` apart and packed at the start; `align` places items within their line (`Stretch`: to the line's size), and grow, shrink, justify and `pushToEnd` act per line. A wrapping row's height follows the width it gets (like wrapping text, through a second layout pass); it can narrow down to its widest item. |
| `columns` | `std::vector<SizeRule>` | `{}` | Not empty: a **grid**. Children fill rows of `columns.size()` cells, left to right, top to bottom, `gap` apart both ways (`direction`, `wrap` unused). Column widths: `fit` = widest cell, `fixed`, `percent` of the inner width, `grow` = widest cell plus a share of the leftover; without room, fit, grow and percent columns shrink down to their cells' minimums. Rows are as tall as their tallest cell. In a cell, `align` (or `alignSelf`) places the item vertically, `justify` (`Start`/`Center`/`End`) horizontally; grow widths and `Stretch` fill the cell. E.g. a form: `{fit(), grow()}` with captions and fields alternating. |

#### `LayoutItem`

**data** · `ecs/layout.hpp`

How a child is sized in its parent's layout. Children without one are laid out with the
defaults (fit × fit, shrink 1); `layoutItemOf(child)` returns the one that applies. Add it
to change the rules (a fixed width, growing, limits).

| Field | Type | Default | Meaning |
|---|---|---|---|
| `width` | `SizeRule` | `fit()` | `SizeRule::fit()`: the content's size. `SizeRule::fixed(px)`: that size. `SizeRule::grow(weight = 1)`: the content's size plus a share of the leftover space by weight; across the direction a growing item fills the container. `SizeRule::percent(p)`: `p` % of the parent's inner size (without padding; a layout root: of the available size); it does not grow or stretch, shrinks like other items, and keeps the automatic minimum unless `minSize` is set. |
| `height` | `SizeRule` | `fit()` | Same, for the height. |
| `minSize` | `vec2` | `{-1, -1}` | Smallest size per axis; negative means the automatic minimum (see below). |
| `maxSize` | `vec2` | infinity | Largest size per axis; growing stops there and the rest goes to other growing items. |
| `shrink` | `float` | `1` | Weight for giving up space when the items do not fit; `0` never goes below the fit size along the container's direction (across it the item is narrowed like any other). |
| `pushToEnd` | `bool` | `false` | The space left over along the direction goes before this item, so it and the items after it sit at the end (CSS `margin-left: auto`; e.g. a header's close button, a footer's buttons). Several pushed items share the space equally. |
| `alignSelf` | `std::optional<LayoutAlign>` | unset | This item's placement across the direction (in a grid: in its row), instead of the container's `align` (CSS `align-self`). |

#### `Floating`

**tag** · `ecs/layout.hpp`

A child of a `LayoutContainer` that layout leaves alone: it keeps its own `Transform2D`
and takes no space (like CSS's `position: absolute`). The engine's overlays have it: the
focus ring, scrollbar tracks, the resize grip (`ResizeHandle` brings it), slider knobs,
dropdown popups. An entity that becomes `Floating` loses the `LayoutRect` layout gave it.

#### `LayoutRect`

**written by** `updateLayout` · `ecs/layout.hpp`

| Field | Type | Meaning |
|---|---|---|
| `size` | `vec2` | The entity's rectangle; its top-left corner is the entity's origin. Boxes and images fill it, text starts at the first baseline below its top, and the whole rect is the hit area. |
| `contentMin` | `vec2` | The smallest size the content can take (resize handles stop there). |

#### Sizing rules

Content sizes for `fit`: text = measured text; image = `ImageVisual::size`; path = from
the entity's origin to the far end of its control points, plus half its stroke; container =
children + gaps + padding; text field = placeholder width (multi-line: at most 12 em) and
`rows` lines (never its content). Sizes are then clamped to `minSize`..`maxSize`.

When the items of a container need more room than it has, they **shrink** along its
direction in proportion to `shrink` × size, each down to its minimum (the others give up
more); across the direction, an item wider than the container is narrowed to it, down to
its minimum. Growing stops at `maxSize` and the rest goes to the other growing items.

Automatic minimums: text and images keep their size (labels never squash), text fields go
down to one em plus padding (their text scrolls), containers need their items' minimums
plus gaps and padding (only padding along an axis they scroll), boxes 0. A `fixed` size
does not shrink, and grows to that automatic minimum when its content needs more (like
CSS's `min-width: auto`: a 320 px panel whose button label gets longer widens instead of
letting the button overflow); give it a `minSize` to keep it fixed (the content then
overflows) or to let it shrink. Wrapping text (`TextVisual::wrap`) narrows down to its
widest word and grows in height instead. Shrinking propagates: a narrowed container lays
its own items out in the smaller space. Positions are rounded to whole (physical) pixels.

A row with a button pushed to its end, a grid form, a wrapping row and percentage widths:

<!-- guide-example: layout-grid-wrap -->
```cpp
using plum::SizeRule;
const flecs::entity window = plum::makeWindow(root, {.width = SizeRule::fixed(300), .gap = 10});
// A header: the close button pushed to the end.
const flecs::entity header =
    plum::spawn(window,
                plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .align = plum::LayoutAlign::Center});
plum::makeLabel(header, "New contact");
plum::makeButton(header, "Close").set<plum::LayoutItem>({.pushToEnd = true});
// A form: a grid with a caption column as wide as its widest caption.
const flecs::entity form = plum::spawn(
    window,
    plum::LayoutContainer{.gap = 8, .align = plum::LayoutAlign::Center,
                          .columns = {SizeRule::fit(), SizeRule::grow()}});
for (const char* caption : {"Name", "E-mail"}) {
  plum::makeLabel(form, caption, 0.0F, plum::ThemeColor::TextDim);
  plum::spawn(form, plum::TextField{.placeholder = caption}, plum::LayoutItem{SizeRule::grow(), SizeRule::fit()});
}
// Tags that wrap into lines.
const flecs::entity tags = plum::spawn(
    window,
    plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 6, .wrap = true});
for (const char* tag : {"family", "work", "sports club", "neighbours", "book club", "school"}) {
  plum::makeButton(tags, tag, {.padding = {8, 2, 8, 2}, .radius = plum::ThemeRadius::Round});
}
// Bars of 30 % and 70 % of the window's inner width.
const flecs::entity bars = plum::spawn(window, plum::LayoutContainer{.direction = plum::LayoutDirection::Row});
for (const auto& [share, role] : {std::pair{30.0F, plum::ThemeColor::Accent}, std::pair{70.0F, plum::ThemeColor::Raised}}) {
  plum::spawn(bars, plum::LayoutItem{SizeRule::percent(share), SizeRule::fixed(8)}, plum::surface(role));
}
```

<img src="images/layout-grid-wrap.png" width="364" alt="A pushed button, a grid form, wrapping tags and percentage bars">
<!-- /guide-example -->

### Pointer interaction

`ecs/interaction.hpp`. `PointerInteraction::update(root, pointer)` maintains the state
tags and emits the pointer events (see [Events](#events)).

#### Tags

| Tag | Kind | Meaning |
|---|---|---|
| `Interactive` | tag | Can be hovered, pressed and clicked. Hit area: its `LayoutRect`, else its `BoxVisual` (rounded corners respected), else its `ImageVisual` rectangle, else the block of its `TextVisual`'s lines and its [`PathVisual`](#pathvisual) where it is drawn. |
| `TracksPointer` | tag | While held, the entity gets `PointerHeld{position, local, released, modifiers}` at the press, every frame and at the release: for areas that follow the pointer (color fields, canvases, custom sliders). |
| `TakesWheel` | tag | The wheel over the entity is its own: it gets `WheelTurned{steps, position, local, modifiers}` instead of a scroll container around it scrolling (zoomable canvases, maps, views that pan). Needs `Interactive`. See [What scrolls a container](#what-scrolls-a-container). |
| `Hovered` | written by `PointerInteraction` | The pointer is over it (topmost entity only). |
| `Pressed` | written by `PointerInteraction` | The primary button went down on it and is still down. |
| `PointerPosition{position, inside}` | world singleton, written by `PointerInteraction` | Where the pointer was at the last pointer update (window pixels). Widgets run before it in a frame, so they read the last frame's, matching the `Hovered` tag. |
| `StateFrom{source}` | data | State colors (`InteractiveColors`, `Themed{.interactive = true}`) follow `source`'s hover/press/drag state instead of the entity's own: a part that lights up while the control around it is hovered. The checkbox box, radio circle and switch track use it. |
| `Dragging` | written by `PointerInteraction` | On a `Draggable` while its drag is active; `pointer.dragging()` returns it. |
| `BeingDragged` | written by `PointerInteraction` | On the drag's target (what moves) while dragging; layout leaves its position alone. |
| `DropHovered` | written by `PointerInteraction` | On the `DropTarget` under a droppable drag. |
| `CarriedByDrag` | written by `PointerInteraction` | While a drag lasts, on what it carries without it being part of the dragged subtree: items snapped to a point inside it (and items snapped onto those), and `PathThrough` entities running through any of them. They draw lifted like the dragged subtree, so a dragged node never covers its own wire ends and wires. |
| `SnapHovered` | written by `PointerInteraction` | On the `SnapPoint` a drag currently snaps to. State colors show it like `DropHovered` (the `dropTarget` color). |
| `(SnappedTo, point)` | relationship, added by `PointerInteraction` | On an item released on a `SnapPoint` (exclusive: one point per item); the item follows the point. Remove it to let the item go. |

#### `PointerCursor`

**data** · `ecs/interaction.hpp`

The mouse pointer's shape over the entity and what is inside it, up to a descendant with a
`PointerCursor` of its own. Something there has to be `Interactive`. While the primary button
holds an entity its shape stays, wherever the pointer goes.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `shape` | `PointerShape` | `Arrow` | `Arrow`, `Hand` (links), `Text`, `Crosshair`, `Move`, `NotAllowed`, `ResizeHorizontal`, `ResizeVertical`, `ResizeDownRight` (a bottom-right corner), `ResizeDownLeft`. The `Resize` shapes name a direction in the entity's own coordinates and turn with it. |

```cpp
card.set<plum::PointerCursor>({plum::PointerShape::Hand});
```

Text fields have `Text`, the dividers of `SplitPane`, `DockSpace` and `TableView` and the
`ResizeHandle` their resize shapes by themselves; buttons keep the arrow, as desktop programs do.
A window or popup inside the entity (a `StackingContext`) does not take its shape.

`UiSystem` gives the shape to the window (`IWindow::setPointerShape`) while the pointer is in it.
In a game that owns its window, set `ui.pointerShape()` yourself while `ui.wantsPointer()`. Over
an entity that shows a `UiTexture` the texture's own shapes do not count.

#### `Draggable`

**data** · `ecs/interaction.hpp`

Pressing the entity and moving the pointer moves `target` by writing its
`Transform2D::position`. The grabbed point stays under the pointer, also under rotated or
scaled parents and while they move. Adds `Interactive`. A laid-out target keeps its slot
while dragged and returns to it (or to its new slot if you reordered it) afterwards.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `target` | `flecs::entity` | invalid (this entity) | What moves. |
| `horizontal` | `bool` | `true` | Moves along x. |
| `vertical` | `bool` | `true` | Moves along y. |
| `min` | `vec2` | −infinity | Smallest position, in the parent's space. |
| `max` | `vec2` | +infinity | Largest position, in the parent's space. |
| `threshold` | `float` | `3` | Pointer movement before the drag starts; less is still a click, more suppresses the click. |
| `dropKind` | `std::string` | empty | Non-empty: the drag can be dropped on `DropTarget`s that accept this kind. |
| `returnUnlessDropped` | `bool` | `false` | Put the target back at its start position when no `DropTarget` took it. |
| `confine` | `bool` | `false` | Keep the target's shape inside its parent's rect (the parent's `LayoutRect`, else its `ClipsChildren` size). The shape is the target's `LayoutRect`, else `BoxVisual`, else `ImageVisual`, else the bounds of its text or path, turned and scaled as it is; the limits narrow so that its upright extent stays inside (a turned box stops with its outermost corner at the edge). Combined with `min`/`max`. A target larger than the parent keeps its left and top edges inside. Snapping skips points that would put it outside. |

#### `DropTarget`

**data** · `ecs/interaction.hpp`

Receives drops (see the `Drop` event). Hit like `Interactive` entities, but need not be
`Interactive`; the dragged subtree is skipped. `pickDropTarget(root, point, kind, skip)`
finds one.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `accepts` | `std::string` | empty | The `Draggable::dropKind` it takes; empty: any non-empty kind. |

#### `FileDropTarget`

**data** · `ecs/interaction.hpp`

Receives files and folders that the user drags from another program (a file manager, the
desktop) and drops on the window, as a `FilesDropped` event. Not a `DropTarget`: that one is for
drags within the UI. The hit area is the same, and controls on it do not get in the way.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `extensions` | `std::vector<std::string>` | empty | What it takes: `"png"`, in either case, with or without the dot. Empty: any file and folder. |

The topmost target under the drop that takes any of the files gets the event; `paths` holds
those it takes, `others` the rest. Where a window without a target covers it, or nothing is
there, the nearest target around that gets it, so one on the root takes what is dropped anywhere.
Nothing goes past a modal. A native window gets its own drops.

```cpp
spawn(panel, LayoutItem{SizeRule::grow(), SizeRule::fixed(80)}, surface(ThemeColor::Raised),
      FileDropTarget{.extensions = {"png", "jpg"}})
    .observe<FilesDropped>([](FilesDropped& dropped) {
      for (const std::filesystem::path& path : dropped.paths) { open(path); }
    });
```

The names come from other programs: show them with `pathText(path)` (UTF-8) and open them with
`openFile(path, "rb")` (`core/file.hpp`), which work for any name on Windows too. There is no
highlight while files are held over a target, since the window system reports the drop only.
In a browser the files are copies in the page's own file system (in memory, a folder of its own
per drop); delete them when they are no longer needed. Without `UiSystem`:
`PointerState::fileDrops`.

#### `SnapPoint`

**data** · `ecs/interaction.hpp`

A point that dragged items snap to: the entity's origin. While a drag whose
`Draggable::dropKind` it accepts brings the item's anchor within `radius` of it, the item
is placed so that its anchor sits exactly on the point (the item's rotation and scale stay);
out of reach, the grabbed point is back under the pointer. Released there, the item gets
`(SnappedTo, point)` and from then on follows the point when it moves (its node is
dragged, its list scrolls, layout moves it). The item is only moved, never reparented, so
the point's clipping and transform do not apply to it: keep items that travel between
places in a common unclipped parent (a canvas, a board, an overlay) and make them
`Floating` inside a layout container. A snap counts as taken: `returnUnlessDropped` does not
send the item back.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `accepts` | `std::string` | empty | The `Draggable::dropKind` it takes; empty: any non-empty kind. |
| `radius` | `float` | `16` | Capture distance, in the point's own coordinates (it scales with the point's parents). |
| `capacity` | `int` | `1` | Items snapped to it at once; `0`: no limit. |

Which point: of the points in reach, the nearest relative to its radius, ties to the one
drawn on top. Left out are points that are `Hidden`, clipped away by a scroll container or
`ClipsChildren`, below the active modal, inside the dragged item, full, or whose position
would break the drag's axis locks or `min`/`max`.

The item's anchor is `SnapAnchor{local, entity}` or, without it, the centre of its
`LayoutRect`, `BoxVisual` or `ImageVisual`, else its origin; `snapAnchorOf(item)` returns it
in the item's coordinates.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `local` | `vec2` | `{0, 0}` | The point, in `entity`'s coordinates (in the item's own without one). |
| `entity` | `flecs::entity` | invalid | Optional: a descendant of the item at any depth whose point snaps (the tip of a plug). Its current place counts, laid out, turned or animated; if it moves relative to the item after the snap, the item moves so the point stays on the snap point. An entity outside the item's subtree cannot be brought onto a point by moving the item: the item's centre is used and a warning is logged when the component is set. |
 Starting to drag a snapped item removes
its `SnappedTo` (`Unsnapped` on the point); deleting the point ends it too.
`updateSnapAttachments(world)` keeps snapped items on their points; `UiSystem::update`
runs it after layout and again at the end of the frame (items being dragged and items a
`LayoutContainer` places are skipped). Events: `SnapEnter`, `SnapLeave`, `Snapped`,
`Unsnapped` (see [Events](#events)).

#### Picking

`pick(root, point)` returns the topmost interactive entity at a point, respecting draw
order (layer, stacking context, z, scene order), transforms, `Hidden` and scroll clipping;
a stacking context's area in front of the point blocks it. `pickTopmost` also returns
such blocking areas. `pickFileDropTarget(root, point, paths)` finds what a drop of files there
would go to.

For tools, `pickVisual(root, point, renderer)` returns the topmost entity *drawn* at a
point, by the same rules but whether it is `Interactive` or not, and behind a modal too
(the Inspector's select mode uses it). What counts as drawn is `visualArea(entity,
renderer)`: a `VisualArea{center, size, radii}` in the entity's own coordinates: its
`LayoutRect` (laid-out containers without a visual too), else its box, image, gradient or
border, a text by its lines (needs the renderer for its font), a path by its control
points plus half its stroke. Picking tests a path itself, not these bounds.

A drag updates the target's `WorldTransform2D` in the same frame (through
`updateWorldTransforms(entity, parentWorld)`, which recomputes one subtree), so dragged
things do not lag a frame behind the pointer.

### Links

`Link{url}` (`ecs/links.hpp`, **data**) makes an entity a link, e.g. a label, an image or a
button; `TextSpan::url` makes words of a text one. Both open with a click, Enter or Space, are
Tab stops, show the hand pointer (unless the entity has a `PointerCursor`) and are links for
screen readers. A link that wraps is clicked on each of its lines and is one Tab stop.

| Component | Field | Type | Default | Meaning |
|---|---|---|---|---|
| `Link` | `url` | `std::string` | empty | The address. Adds `Interactive` and `Focusable`. |

A link used sends `LinkOpened{url, handled}` on it, which bubbles: a text or a window hears of
all links in it. A `Click` handler that sets `handled` keeps the link from being used; a `Click`
the program emits itself does not use it. Unless a `LinkOpened` handler sets `handled`, the address goes to the `IUrlOpener` given to
`ui.setUrlOpener(...)`, which opens only `http`, `https` and `mailto`
([Opening web addresses](#opening-web-addresses)). So a program takes its own addresses
(`"app:shortcuts"`) and may ask before it opens others. See the recipe
[Styled text and links](#styled-text-and-links).

For headings of a longer text set `Accessible{.role = AccessRole::Heading}`: screen readers
jump from one to the next.

### Keyboard focus

`ecs/focus.hpp`. `FocusManager::update(root, events, &pointer)` moves focus and routes
keys and text (see [Events](#events)). Whenever focus moves into a window, by Tab, code or
a press, the windows around it (`StackingContext`s with `raiseOnPress`) come to the front,
as a press would bring them. When a modal closes, focus goes back to what was focused when
it opened (see [`Modal`](#modal)).

#### Tags

| Tag | Kind | Meaning |
|---|---|---|
| `Focusable` | tag | Can receive focus: Tab/Shift+Tab cycle in scene order, clicking focuses it. Removed while the entity has the focus, the focus goes. |
| `OutOfTabOrder` | tag | On a `Focusable`: clicks and `requestFocus` focus it, Tab and Shift+Tab pass over it (HTML's `tabindex="-1"`). Radio groups and tab bars use it to be one Tab stop. |
| `Adjustable{horizontal, vertical}` | data | On an `Interactive`, `Focusable` control whose value keys change, as a slider's (`{true, false}` by default). Enter and Space are no click on it, and containers around it do not scroll by its keys: the arrows along the axes named, PageUp, PageDown, Home, End. Its own `KeyInput` handler changes the value. |
| `FocusesParent` | tag | On a part that takes the pointer itself (a slider's knob, a star of a rating): a press on it focuses the entity it is in. |
| `AcceptsText` | tag | Enter and Space are input for it instead of activating it like a button. |
| `KeepsFocus` | tag | Presses on it or anything inside it leave focus where it is (scrollbars, a dropdown's popup). |
| `FocusMovesToNextRow` | tag | On what has the rows of a list (the container of `bindEach`, the list of `bindList`, the table of `bindTable`): the focus of a removed row goes to the next one. See [Lists](#lists-bindeach). |
| `NoFocusRing` | tag | No focus ring while it has focus (a popup menu that shows its own highlight). |
| `FocusRequest{target, pending}` | world singleton | Set by `requestFocus(world, entity)`: the `FocusManager` moves focus there at its next update (an invalid entity clears focus). For code without the `FocusManager`, such as widgets; safe inside event handlers. |
| `Focused` | written by `FocusManager` | Has focus; receives `KeyInput`, `TextInput` and `TextComposition`. |
| `FocusRing` | written by `FocusManager` | On the focus ring entity (see below). |

A focused `Interactive` entity without `AcceptsText` or `Adjustable` is clicked by Enter or Space (a
`Click` event), unless a `KeyInput` observer already handled the key. Clicking anything
that is not focusable clears focus. `FocusManager::focus(entity)` sets focus from code.

`localArrow(control, key)` says what an arrow key means to a control as it is drawn, turned or
not: a `LocalArrow{axis, sign}` (axis 0: its x, 1: its y; sign 1: up along it, -1: down), or nothing
if the key is no arrow. On a slider turned upright, Up and Down move the knob.

**The focus ring is an entity** (`focus.ring()`): the `FocusManager` keeps it as a child of
the focused entity, a `BorderVisual` just outside its rect (or box or image), so it moves,
clips and stacks with it, and hides it when nothing is focused. Around rounded corners it
is rounded too (the entity's radius plus its distance).

#### `FocusRingStyle`

**world singleton** · `ecs/focus.hpp`

The focus ring's look; defaults apply when it is not set.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `enabled` | `bool` | `true` | `false` turns the ring off. |
| `gap` | `float` | `2` | Space between the entity's edge and the ring. |
| `width` | `float` | `2` | Thickness of the ring. |
| `color` | `optional<vec4>` | unset | Unset: the theme's `Focus` color. |
| `zOffset` | `float` | `100` | Added to the focused entity's z, so the ring draws above it. |

#### `FocusNavigation`

**world singleton** · `ecs/focus.hpp`

Moving the focus to the control next to the focused one, as another way than Tab; defaults
apply when it is not set.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `arrowKeys` | `bool` | `false` | The arrow keys (without modifiers, also held) do it. |
| `gamepad` | `bool` | `true` | Gamepads do it, and press buttons, see [gamepads](#gamepads). |

```cpp
world.set<plum::FocusNavigation>({.arrowKeys = true});  // a game's menus
```

- The nearest control in the direction gets the focus, by where the controls are drawn (turned
  and scaled ones too); nothing wraps at the edge. The controls are those Tab stops at: no
  hidden, disabled or `OutOfTabOrder` ones. With nothing focused, the first visible one takes it.
- Controls that use an arrow themselves keep it: text fields, lists, trees, radio groups, tab
  bars, menus, dropdowns; Tab leaves them. Sliders keep the two along them, so the other two do. Your own do by setting `KeyInput::handled`.
- It looks in the `ScrollContainer` around the focused control first, then in its window, then in
  everything. A control scrolled out of view there comes into view. A container without one in
  that direction scrolls instead, to its end, before the focus leaves it; elsewhere arrows no
  longer scroll (PageUp, PageDown, Home, End and the wheel do). What only another container has
  scrolled away is not gone to.
- An open modal keeps the focus inside.

`FocusManager::moveFocus(root, FocusDirection::Right)` does the same from code, whatever the
setting, and returns whether anything moved (`ui.focus()` is the main window's manager).

#### Gamepads

The connected gamepads work the UI like a keyboard, unless `FocusNavigation::gamepad` is off:

| Gamepad | Does |
|---|---|
| D-pad, left stick | An arrow key for a control that uses it, else moves the focus (see above; `arrowKeys` need not be on). Held, it repeats after 0.4 s, about nine times a second. Out of a text field they always lead. |
| A | Enter: presses the focused button, opens a dropdown, picks a menu's item. Nothing in a text field. |
| B | Escape: closes a menu, or a modal with `closeOnEscape`; else clears the focus. |
| LB, RB | Shift+Tab and Tab, also out of lists, tab bars and others that keep the arrows. |

The button names are those of an Xbox pad and stand for places: `GamepadButton::A` is the lower
of the four, the cross on a PlayStation pad. `gamepadButtonName(button)` is a text for hints.

A game takes the pad for itself while no menu is open:

```cpp
world.set<plum::FocusNavigation>({.gamepad = false});  // and {} again with the menu

for (const plum::Gamepad& pad : window->gamepads()) {  // each frame
  walk(pad.leftStick);                                 // -1 to 1, y > 0: down
  if (pad.down(plum::GamepadButton::A)) { /* held */ }
}
root.observe<plum::GamepadInput>([](plum::GamepadInput& input) {
  if (input.event.action == plum::GamepadAction::Pressed && input.event.button == plum::GamepadButton::Start) {
    input.handled = true;  // the UI does nothing else with it
  }
});
```

- **State:** `IWindow::gamepads()` (`platform/gamepad.hpp`): `id` (the same while connected),
  `name`, the buttons (`down(button)`), both sticks and triggers (0 to 1). A stick's first 20%
  and a trigger's first 5% count as nothing; the rest is stretched, so nothing jumps there.
- **Events:** each button going down or up, `Connected` and `Disconnected` are `GamepadEvent`s
  among the window's `inputEvents()`, and arrive as `GamepadInput` at the focused entity (else
  the modal or the root) and bubble up like `KeyInput`.
- **Focus:** a window without the keyboard focus sees its gamepads at rest. What was held when
  it got the focus counts once it was let go; so does a stick held when `gamepad` is turned on.
- **Sleeping:** gamepads send no events. With one connected and a window in front, the
  [on-demand](#on-demand-frames) loop looks at it 60 times a second, without drawing; with none it sleeps as
  before (a new one is noticed within a second).
- Known are pads in GLFW's mapping database, in a browser those with the "standard" mapping;
  browsers tell of a pad only after its first button press.
- A program with windows of its own passes the states to `HostInput::updateGamepads(pads, active)`
  once a frame. A `UiTexture` gets the buttons (among the events of `sendInput`), not the sticks.

#### `KeyboardShortcuts`

**world singleton** · `ecs/focus.hpp`

Which editing shortcuts widgets use (see [Text fields](#text-fields)).

| Field | Type | Default | Meaning |
|---|---|---|---|
| `style` | `ShortcutStyle` | `hostShortcutStyle()` | `Standard` (Ctrl) or `Mac` (Cmd and Option). The default is `Mac` on macOS and, on the web, in browsers on a Mac, iPhone or iPad. |

`setShortcutStyle(world, style)` sets it, `shortcutStyleOf(world)` reads it.

#### Keys and keyboard layouts

A `KeyEvent` (in `KeyInput::event`) names its key twice, with the names of a US keyboard:

| Field | Meaning | For |
|---|---|---|
| `key` | The key by what it types, wherever the layout has it: on a German keyboard `Key::Z` is the key labelled Z, on a French one `Key::A` the one labelled A. | Shortcuts: Ctrl+Z, `Shortcut{.key = Key::Q}`, and everything the engine's widgets do. |
| `place` | Where the key is: `Key::W` is the second letter key of the top row, whatever it types. | Keys used by their position: a game's movement on W, A, S and D, which a French keyboard labels Z, Q, S and D. |

They are the same for keys that type no character (arrows, Enter, F1). Text is neither: it
arrives as `TextInput`.

```cpp
root.observe<plum::KeyInput>([](plum::KeyInput& input) {
  if (input.event.place == plum::Key::W) { /* walk */ }      // by position
  if (input.event.key == plum::Key::M) { /* open the map */ }  // by the letter
});
```

The rules, in `KeyLayout` (`platform/key_layout.hpp`): the character is the one typed without
Shift; the digit row keeps its digits (a French one types signs there); a key whose character no
`Key` is named after (`ö`) keeps the name of its place, or is `Key::Unknown` if another key
has that name; layouts without Latin letters (Russian, Greek, Hebrew) go by the place. The
layout in use when the key is pressed counts. In a browser the same is found from
`KeyboardEvent.key` and `code`, one key at a time. A program that feeds [`HostInput`](#embedding-in-a-game) passes both,
`key(key, action, place)`; `KeyLayout::of(characterAt)` makes one of the other.

### File dialogs

**service** · `platform/file_dialog.hpp`

`IFileDialogs` (from `getWindowComponent()`) shows the system's dialogs. Connect it once with
`ui.setFileDialogs(dialogs)`; `ui.fileDialogs()` gives it back.

| Function | Asks for |
|---|---|
| `open(options, callback)` | one file that exists |
| `openSeveral(options, callback)` | one or more files that exist |
| `save(options, callback)` | where to write a file; the system asks before an existing one is chosen |
| `chooseFolder(options, callback)` | one folder that exists |
| `show(kind, options, callback)` | the one named by `FileDialogKind` |
| `supports(kind)`, `isOpen()`, `cancel()` | whether that kind can be there at all; whether one is open; closes it |

| `FileDialogOptions` | Default | Meaning |
|---|---|---|
| `title` | the system's | What it is for. |
| `filters` | every file | `FileFilter{name, extensions}` each; the first is chosen at the start. No extensions: every file. |
| `folder` | the system's choice | Where it starts. |
| `suggestedName` | empty | `save`: the file's name at the start. |
| `owner` | null | The window it stays above and closes with (macOS: slides out of its title bar). A hidden or minimized one does not count. |

Frames go on while a dialog is open. The callback gets a `FileDialogResult{outcome, paths, message}`
once, on the UI thread at the start of a later frame:

| `outcome` | |
|---|---|
| `Chosen` | `paths` has what was chosen (`result.chosen()`). Show names with `pathText(path)`, open them with `openFile(path, "rb")` (`core/file.hpp`). |
| `Cancelled` | By the user, by `cancel()`, or because the owner window went. |
| `Busy` | Another dialog of the program was open. It stays; there is one at a time. |
| `Unavailable` | There is no such dialog here; `message` says why. |

When the program ends with a dialog open, the callback is not called. What it captures may be gone
by the time it runs (a window closed meanwhile): keep States or check `is_alive()`.

The systems differ:

- **macOS** shows the files of all filters together, since its dialogs have no choice of filter.
  Names with accents may come decomposed (`u` and U+0308 for `ü`): do not compare them byte by byte.
- **Windows** adds the first filter's first extension to a name typed without one.
- **Linux** asks the desktop's portal (`org.freedesktop.portal.FileChooser`), else runs `kdialog` or
  `zenity`; without any of them the result is `Unavailable`. libdbus is loaded at run time, so a
  program needs nothing installed to start. A saved name may lack its extension: add it if you want
  one. The owner window still takes input while the dialog is open.
- **Browsers** open a dialog only as the answer to a click or a key press. The files are copies in the
  page's own file system. `save` asks nothing: it gives a path there, and what the callback has written
  to it when it returns is downloaded. There are no folders to choose.

In tests, `tests/fake_file_dialogs.hpp` shows an `IFileDialogs` that the test answers. See the recipe
[Opening and saving files](#opening-and-saving-files).

### Opening web addresses

`IUrlOpener::open(url)` (`platform/url_opener.hpp`, from `getWindowComponent()`) hands an address
to the user's browser or mail program; on the web it opens a new tab. Only `http`, `https` and
`mailto` addresses in plain ASCII are opened (`isOpenableUrl(url)` tells): anything else could
start a program when the address comes from someone else's text. It returns false, with a
warning, for the others and when the system has nothing to open it with. On the web call it soon
after a click or key, or the browser blocks the tab. Linux needs `xdg-open`.

### The page's address on the web

`IPageAddress` (`platform/page_address.hpp`, from `getWindowComponent()`) is the part of the web
page's address after its `#`: with it a place in your program has a link, and the browser's Back
and Forward go through the places visited.

| Function | Meaning |
|---|---|
| `fragment()` | The part after `#`, percent-decoded; empty without one. |
| `go(fragment)` | The user went to another place: the address changes, and Back returns from it. |
| `replace(fragment)` | The same without an entry in the history, e.g. for the place the program starts at. |
| `onChange(handler)` | `handler(fragment)` runs when the user changed it (Back, Forward, an edited address), not for `go` and `replace`. |

```cpp
plum::IPageAddress* address = injector.get<plum::IPageAddress*>();
showLesson(address->fragment());  // someone may have followed a link to it
address->onChange([](const std::string& lesson) { showLesson(lesson); });
// ... and where the user chooses a lesson:
address->go("layout");
```

Anyone can make a link with anything after the `#`: look it up among the places you have, and
ignore what is not there. Elsewhere than on the web it only keeps what you set and `onChange` never
runs, so the same code works everywhere. The sandbox's Gallery does it: `sandbox.html#Text`.

### Text fields

`ecs/text_field.hpp`. `registerTextFieldComponents(world, clipboard)` once (`UiSystem` does it),
`updateTextFields(...)` every frame after `FocusManager::update` (part of `UiSystem::update`).

#### `TextField`

**data** · `ecs/text_field.hpp`

An editable text, single- or multi-line. Adds `Interactive`, `Focusable` and
`AcceptsText`. Must be laid out (a child of a `LayoutContainer`). Without a `BoxVisual`
of its own it gets the theme's background: `BoxVisual` + `Themed{.box = Field, .radius =
Control}`; give it a `BoxVisual` for another one.
Fit size: the placeholder's width (multi-line: at most 12 em, and the placeholder wraps)
by `rows` lines, never the typed text (a read-only field fits its text). `text` is what is typed: read it, set it
(followed by `modified<TextField>()`, as with any component), or bind it:
`bind(e, &TextField::text, name)`.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `text` | `std::string` | empty | What is typed; follows every edit. Set from code, the caret goes to its end (read-only: it and the scrolling stay where they are) and the undo history starts anew (no `TextChanged`). |
| `fontPath` | `std::string` | empty | Font file, as in `TextVisual`. |
| `font` | `FontHandle` | empty | Font used when `fontPath` is empty; with neither, the default font. |
| `textSize` | `float` | `0` | Pixels per em; `0` = the theme's `textSize`. |
| `placeholder` | `std::string` | empty | Shown (dimmed) while the field is empty. |
| `multiline` | `bool` | `false` | Enter inserts line breaks and long lines wrap at the field's width ([where](#line-breaking)). |
| `rows` | `int` | `1` | Lines of height the field asks for (multi-line). |
| `padding` | `vec2` | `{8, 5}` | Space between the edges and the text: horizontal, vertical. |
| `color` | `optional<vec4>` | unset | Text; unset: theme `Text`. |
| `placeholderColor` | `optional<vec4>` | unset | Placeholder; unset: theme `TextDim`. |
| `selectionColor` | `optional<vec4>` | unset | Selection background; unset: theme `Selection`. |
| `caretColor` | `optional<vec4>` | unset | Caret; unset: theme `Text`. |
| `scrollbarColor` | `optional<vec4>` | unset | Multi-line scrollbar thumb; unset: theme `Scrollbar`. |
| `features` | `std::string` | empty | OpenType features for text and placeholder, as in `TextVisual`. |
| `align` | `TextAlign` | `Start` | Line alignment inside the field, as in `TextVisual` (right-to-left text starts at the right edge). Lines wider than the field start at the left and scroll. |
| `direction` | `TextDirection` | `Auto` | Of its paragraphs and the placeholder, as in `TextVisual`. An empty right-to-left field has its caret at the right edge. |
| `maxLength` | `size_t` | `0` | At most this many characters (code points); pastes are cut to fit. `0`: no limit. |
| `accepts` | `std::function<bool(char32_t)>` | empty (all) | Filter for typed and pasted characters; others are dropped. Presets: `plum::textFilters::digits`, `decimal`, `hexDigits`. |
| `password` | `bool` | `false` | One bullet per character; copy and cut are refused. Forces single-line. |
| `readOnly` | `bool` | `false` | The user can select and copy, not change ([below](#text-to-select-and-copy)). |
| `spans` | `vector<TextSpan>` | empty | Parts of `text` in other colors or underlined, as in `TextVisual` (`color`, `role`, `underline`; their fonts and addresses are not used). They stay where they are when the text changes: set them again in a `TextChanged` handler, which shows in the same frame. Not used in password fields. |

#### Text to select and copy

`TextField{.readOnly = true}` shows text the user can select and copy but not change, such as code
or a log. Unlike an editable field it fits its text, wrapped lines included (`rows` is the least;
with less height, e.g. a fixed one, it scrolls). Its caret does not blink, arrows, Home and End move
it, and every key that would change the text goes on to the entities around it: Ctrl+Z reaches your
undo, Page Up and Down scroll the page. It has no `AcceptsText`, so no input method or keyboard on a
screen opens, and screen readers hear that it is read-only. Your code can still set `text`; `Persist`
does not save it. See the recipe [Code to select and copy](#code-to-select-and-copy).

**State** (`TextFieldState`): `editor` (`TextEditor`: caret, selection and undo history;
`editor.selectAll()`, `moveTo()`, `undo()` and `redo()` work in code, and `text` follows with the next
update); the fields after it (`lines`, `scroll`, `scrollRange`, ...) are for reading.

<!-- guide-example: form -->
```cpp
const flecs::entity window =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(300), .gap = 8, .title = "Profile"});
plum::spawn(window, plum::TextField{.text = "Ada Lovelace", .placeholder = "Name"});
plum::spawn(window, plum::TextField{.placeholder = "Password", .password = true});
plum::spawn(window,
            plum::TextField{.placeholder = "About you (several lines)", .multiline = true, .rows = 3});
plum::spawn(window, plum::Checkbox{.checked = true, .label = "Remember me"});
plum::makeButton(window, "Sign in", {.role = plum::ThemeColor::Accent});
```

<img src="images/form.png" width="364" alt="A form with text fields, a checkbox and a button">
<!-- /guide-example -->

#### Behavior

Undo: Ctrl+Z (Mac: Cmd+Z); typing a word or a run of Backspaces is one step. Redo: Ctrl+Y
or Ctrl+Shift+Z (Mac: Cmd+Shift+Z). Multi-line fields whose text is taller than the field
show a scrollbar in the right padding (drag the thumb, press beside it to page) and
scroll with the wheel; they follow the caret after edits and caret moves only, so
scrolling away sticks.

Keys follow the world's **shortcut style** (`ShortcutStyle`, in `platform/input.hpp`; see
[`KeyboardShortcuts`](#keyboardshortcuts)).

- `Standard` (Windows, Linux): arrows (Ctrl: words, Shift: select), Home/End (multi-line:
  visual line, Ctrl: whole text), Up/Down (multi-line), Backspace/Delete (Ctrl: words),
  Ctrl+A/C/X/V, Escape (clear selection), Enter (single-line: submit; multi-line: new
  line, Ctrl+Enter: submit).
- `Mac`: Cmd replaces Ctrl for A/C/X/V/Z, Cmd+Shift+Z redoes and Cmd+Enter submits;
  Option+arrows and Option+Backspace/Delete act on words; Cmd+Left/Right go to the
  start/end of the visual line, Cmd+Up/Down to the start/end of the text (Shift selects),
  Cmd+Backspace/Delete erase to the line's start/end (at that edge already: the line break
  beyond it); Ctrl+A and Ctrl+E go to the line's start and end, Ctrl+K erases to its end;
  Option+letters type (dead keys), other Ctrl+letters, F1 to F12 and the Menu key bubble on.

Mouse: click places the caret, drag selects, double click selects a word, Shift+click
extends the selection. Words of Thai, Lao, Khmer and Burmese are found if the program [loads them](#words-without-spaces).

#### Input methods

Chinese, Japanese and Korean (and dead keys on macOS and the web) are typed through the
system's input method, which shows text before it is accepted. A `TextField` draws that
text underlined at its caret, in place of the selection, and the list of candidates opens
next to it. The clause being converted has a line twice as thick, where the system tells
which one it is (macOS, Windows, X11, and browsers that select it, such as Chrome). Until it is accepted it is not in `text()` and there is no `TextChanged`;
then it arrives like typed characters (`maxLength` and `accepts` apply). Keys the input
method uses, such as the Enter that accepts, reach nobody. Pressing the mouse or leaving
the field keeps what is shown.

Input methods are on while an entity with `AcceptsText` has focus, except in password
fields; everywhere else keys are plain keys. A text widget of your own gets the text being
composed in `TextComposition` events (`caret`, and the clause from `clauseStart` to
`clauseEnd`, as byte offsets; equal: no clause); ignoring them is fine, what is accepted still
arrives as `TextInput`. The font needs the characters: set fallbacks
(`FontHandle::setFallbacks`).

| Platform | |
|---|---|
| macOS, web, Windows | as described (Windows: not tried on a PC yet) |
| Linux (Wayland) | not there yet: keys are plain keys |
| Linux (X11) | as described where the input method lets programs show the text (IBus does; Fcitx 5 with "Use On The Spot Style" on in its "X Input Method Frontend" add-on, which is off at first). Otherwise it shows the text in its own window, next to the caret, and accepted text arrives. Not tried by hand yet |

On X11 this needs GLFW with PLUM's patch (`nix/glfw-x11-preedit.patch`), which the nix shells
and the portable Linux programs have; with another GLFW accepted text arrives.

In code of your own that has no `UiSystem`: `IWindow::setTextInput(area)` turns input
methods on (`area`: the caret, in logical pixels) or off, `CompositionEvent`s arrive among
the `inputEvents()`, and `IWindow::cancelComposition()` drops what is being composed. For the keyboard
of a phone's browser there are two more: `setPasswordInput(area)` while a password field has the focus, and
`setTextInputPicker(picker)`, a function that says what is typed at a point (`TextInputKind`), since a
browser opens its keyboard only in the moment the finger lifts, not in the next frame.

### Scrolling

`ecs/scroll.hpp`. `ScrollInteraction::update(root, pointer, focused, events, seconds)`
every frame before layout.

#### `ScrollContainer`

**data** · `ecs/scroll.hpp`

On a `LayoutContainer` with a fixed or grow size: its children are shifted by `offset`, and
what does not fit scrolls. Children that can shrink (another scrolling area, a read-only text
field) first do, down to their minimum: put a page of such things into one column with
`LayoutItem{.shrink = 0}`, and all of it keeps its full size.

The subtree is clipped to the container. The clip follows the container's shape: rounded corners (its `Themed::radius` or `BoxVisual::cornerRadii`; a
container without a visible box can take a radius through `Themed{.radius = ...}`) and
rotation or scale are clipped exactly, with antialiased edges, and picking uses the same
shape (a row's corner cut off by the container cannot be clicked). Nested containers
clip by all of their shapes at once, every level exact (up to 8 rounded or rotated levels;
deeper ones clip to their rectangles). Content scrolled out of
view costs little: laid-out text outside the clip is neither shaped nor drawn, and quads
outside their clip are dropped before sorting.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `vertical` | `bool` | `true` | Scrolls up and down. |
| `horizontal` | `bool` | `false` | Scrolls sideways. |
| `wheelStep` | `float` | `48` | Pixels per wheel step and per arrow key press (a held key speeds up to four times that). |
| `showScrollbars` | `bool` | `true` | Draws the scrollbars and makes them draggable. |
| `scrollbarColor` | `optional<vec4>` | unset | Thumb color; unset: theme `Scrollbar`. |
| `smooth` | `bool` | `true` | Ease towards new offsets (about 0.15 s); needs `seconds` in `ScrollInteraction::update`. |

**State** (`ScrollState`, written by `updateLayout` and `ScrollInteraction`):

| Field | Type | Meaning |
|---|---|---|
| `offset` | `vec2` | How far the content is scrolled (>= 0). Set it to jump: `list.ensure<ScrollState>().offset.y = 0`. |
| `content` | `vec2` | Size of the laid-out content, padding included. |
| `viewport` | `vec2` | Size of the container. |
| `target` | `vec2` | Where a smooth scroll is heading (valid while `animating`). |
| `animating` | `bool` | A smooth scroll is in progress. |
| `barActive` | `bvec2` | A bar is hovered or dragged (drawn 8 px wide instead of 4). |

Methods: `maxOffset()` (content − viewport, at least 0), `destination()` (`target` while
animating, else `offset`).

`scrollIntoView(entity)` scrolls every scroll container around an entity so that it is in
view, as focus does when it moves (smoothly where the container is smooth; a container
already showing it, or filled by it, does not move). It is a request (the `ScrollIntoView` tag) carried out
by the next `ScrollInteraction::update` once the entity is laid out, so an entity made in
this frame works too; it waits while the entity has no layout and goes with the entity.
For selections made from code and search results; a `TreeView` uses it for its own.

#### `ScrollbarTrack`

**written by** the engine (created automatically) · `ecs/scroll.hpp`

Two children of every `ScrollContainer`: invisible 12 px `Interactive` strips along the
edges, placed by layout and `Hidden` while there is nothing to scroll. They take presses
on the bar (the content below is not clicked, focus does not change). They are
`Floating`, so they are not content; skip them if you walk a container's children.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `axis` | `int` | `1` | `0`: the horizontal bar, `1`: the vertical bar. |

#### What scrolls a container

In `ScrollInteraction::update`, but for the finger:

- **Wheel:** the innermost container under the pointer that can still move, then outer
  ones (chaining). "Under the pointer" is exact, as for clicks: a turned or rounded
  container takes the wheel only over its drawn shape, and content clipped away by an
  outer container or `ClipsChildren` takes none. Shift+wheel scrolls sideways. A multi-line text field under the
  pointer that can still scroll takes the wheel first. A `TakesWheel` entity around the
  topmost `Interactive` one under the pointer, with no scroll container in between, takes
  it instead: it gets `WheelTurned` and nothing scrolls. Conventionally the wheel pans
  such a canvas and Ctrl+wheel (`modifiers.control`, which a browser also sets for a
  touchpad pinch; or `primaryModifier(modifiers, style)`, Cmd on a Mac) zooms it about
  `local`; the Gallery's Scrolling page has one.
- **Scrollbars:** drag the thumb (the content follows at once), or press the track beside
  it to page towards the pointer.
- **Keys** (`events`): arrows by `wheelStep`, more the longer one is held (from 0.6 s after
  the press, four times as much from 2.6 s; needs `seconds`), PageUp/PageDown by 7/8 of the viewport,
  Home/End to the ends, in the innermost container around the focused entity that can
  move, or the one under the pointer when nothing is focused. Not while a text field has
  focus, and (Left and Right apart) not while a `ListView` or `TableView` with a selection
  has it, which uses them itself (a table's header uses Left, Right, Home and End); Ctrl/Alt/Super combinations are left alone, except Cmd+Up/Down, which jump to the
  ends with the `Mac` shortcut style.
- **A finger** (`PointerState::touch`; in a browser) that moves more than 8 px scrolls the
  innermost container under it that can move that way, by as much as it moves, and lets it
  glide on when it leaves while moving; one swipe scrolls one container. Nothing is pressed
  or clicked by it. A finger drags like a mouse where nothing scrolls in its direction (a
  slider in a list is slid sideways, a swipe up or down over it scrolls the list), after resting for 0.35 s
  (a `Draggable` in a list, selecting text), and at once on `TracksPointer` and `TakesWheel` entities and a
  scrollbar's thumb. So a press on something that scrolls comes when the finger is lifted (a tap), with the
  release. `TouchInteraction` does this before everything else sees the pointer.
- **A long press** (0.35 s without moving) opens the context menu: it sends `ContextRequested` as a right click
  does, and if something handles that, the finger does nothing more, so lifting it neither clicks nor chooses an
  item. If nothing does, the press goes on as above. So an entity with a `ContextMenu` inside something that
  scrolls is dragged by a finger only in a direction that does not scroll. What follows the pointer (`TracksPointer`,
  such as a slider's knob, but not on a canvas) asks for no menu.
- **Two fingers** (`PointerState::secondFinger`) turn the wheel at the point between them: a step for 48 px that
  both move, and with Ctrl a step for 1.25 times the distance that they spread. A `TakesWheel` canvas gets
  that as `WheelTurned` without code of its own, and stays under the fingers if it zooms by
  `pow(1.25, steps.y)` and pans by `steps * 48`. Anything else scrolls and does not zoom. When the second
  finger comes down, what the first one pressed or dragged ends without a click or a drop; when one lifts, the other
  does nothing more.
- **Auto-scroll:** while something inside is dragged (`Dragging`) or a text field inside
  is drag-selecting, the pointer near or past an edge scrolls, faster the further out.
- **Focus:** when focus moves into a container, the focused entity is scrolled into view.

With `seconds` (a monotonic clock) wheel, keys, paging and scroll-into-view ease towards
their target; without it they jump. `visibleClip(entity)` gives the clip rectangle the
scene applies to an entity, for overlays you draw yourself (the rectangle only, not a
rounded or rotated shape; child entities get both).

<!-- guide-example: scroll-list -->
```cpp
const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(200), .title = "Files"});
const flecs::entity list =
    plum::spawn(window,
                plum::LayoutContainer{.gap = 2, .align = plum::LayoutAlign::Stretch},
                plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(140)},
                plum::ScrollContainer{},
                plum::ReorderableChildren{});  // rows reorder by drag and drop
for (int i = 1; i <= 20; ++i) {
  plum::makeButton(list, "file-" + std::to_string(i) + ".txt",
                   {.role = i % 2 == 0 ? plum::ThemeColor::Raised : plum::ThemeColor::Surface,
                    .textSize = 14,
                    .padding = {8, 4, 8, 4},
                    .justify = plum::LayoutJustify::Start});
}
```

<img src="images/scroll-list.png" width="264" alt="A scrolling list">
<!-- /guide-example -->

### Animation

`ecs/animation.hpp`. `registerAnimationComponents(world)` once (`UiSystem` does),
`updateAnimations(world, seconds)` every frame before layout (step 0 of the frame loop),
`updateAnimationTargets(world)` after the frame's handlers (`UiSystem::update` does both).
Two ways to make things move: **field animations** (`animate`), ready-made motions of a
component's value that need no code per frame, and **`Animated`** callbacks for anything
else. Both run on the time given to `updateAnimations`; with `Application::seconds()` it
stops while the application is paused (see [The frame loop](#the-frame-loop)).

#### Field animations

```cpp
const plum::AnimatedField rotation = plum::field(&plum::Transform2D::rotation);
plum::animate(icon, plum::spin(2.0F));                                     // turns forever
plum::animate(badge, plum::Tween{.field = plum::field(&plum::Transform2D::scale),
                                     .to = glm::vec2{1.3F}, .seconds = 0.4F,
                                     .repeat = -1, .yoyo = true});             // pulses
plum::animate(panel, plum::Transition{.field = plum::field(&plum::Transform2D::position)});
panel.ensure<plum::Transform2D>().position.x = 300;  // slides there in 0.25 s
```

**Fields.** `plum::field(&Component::member)` names a `float`, `glm::vec2`, `glm::vec3` or
`glm::vec4` member of a component (`Transform2D::position`, `rotation`, `scale`,
`BoxVisual::color` and `size`, `TextVisual::color`, `ImageVisual::tint`, a member of your
own component...). It is read from the entity's component (a default one when it has none)
and written with `ensure` + `modified`, so layout and widgets see the change. For anything
else (one component of a vector, a value spread over several fields) give a name and two
functions: `plum::field<float>("x", read, write)` with `read(entity) -> float` and
`write(entity, float)`. Fields are equal when they name the same member (or name).

**Animations.** `animate(entity, animation)` starts one; an animation of the same field on
that entity is replaced (the value stays where it is). Safe in event handlers. Values
(`to`, `from`, `value`, `perSecond`) are a `FieldValue`, made from a float or vector of the field's
type.

| Animation | Fields (default) | What it does |
|---|---|---|
| `Tween` | `field`, `to`, `from` (the current value), `seconds` (0.25), `delay` (0), `ease` (`ease::inOutCubic`), `repeat` (0; -1 forever), `yoyo` (false) | From `from` to `to` in `seconds` after `delay`, shaped by `ease`; `repeat` more runs, every other one backwards with `yoyo`. An explicit `from` is written at once (also during the delay). Starts with the next `updateAnimations`. Ends exactly on its last value (`to`, or `from` when a yoyo's last run went back) and emits `AnimationFinished`. |
| `Keyframes` | `field`, `frames`, `seconds` (1), `delay` (0), `repeat` (0; -1 forever), `yoyo` (false) | Through several values in `seconds`: a shake, a pulse with a rest. Each `Keyframe` has `at` (0 at the start, 1 at the end), `value` and `ease` (`ease::inOutCubic`), which shapes the way to it from the one before. The order in the list does not matter; `at` is kept within 0 and 1. Without a frame at 0 it starts at the current value, so a single frame is a tween that rests at its end; without one at 1 the last value is held until the end. Of two frames at the same time the later in the list counts from then on: the value jumps. A frame at 0 is written at once, like a tween's `from`. Repeats, end and event are a `Tween`'s. While the value rests it asks for no frames; without `frames` nothing starts. |
| `Rate` | `field`, `perSecond` | Adds `perSecond` × the time passed every frame, for as long as it runs (other changes to the value stay). `spin(radiansPerSecond)` is a `Rate` of `Transform2D::rotation`. |
| `Transition` | `field`, `seconds` (0.25), `ease` (`ease::outCubic`) | Follows changes: when code sets the field (in a handler, through a binding, anywhere), it moves there from the value shown, instead of jumping. A change on the way starts over from where it is. Emits `AnimationFinished` on arrival. |
| `Spring` | `field`, `stiffness` (170), `damping` (26), `mass` (1), `precision` (0.001) | Follows changes like `Transition`, moved by a damped spring: keeps its speed when the target changes, overshoots when damping is below critical (2 √(stiffness × mass)), and rests on the target (emitting `AnimationFinished`) once value and speed are within `precision`. |

Easings (`plum::Easing`, any `float(float)` from 0..1 to 0..1): `ease::linear`, `inQuad`,
`outQuad`, `inOutQuad`, `inCubic`, `outCubic`, `inOutCubic`, `inOutSine`, `outBack`
(overshoots a little), and `ease::cubicBezier(x1, y1, x2, y2)` as in CSS.

**Control.** `stopAnimation(entity, field)` and `stopAnimations(entity)` stop (the value
stays, no `AnimationFinished`); `pauseAnimations(entity, paused)` pauses all of an entity's
animations, which continue where they were when resumed; `animating(entity, field)` tells
whether one is moving. A followed field shows the value on its way: code that changes it
relative to itself reads `animationTarget(entity, field)` (where it is heading: a
`glm::vec4`, the first components used) instead of the field.

**When they run.** `updateAnimations` advances them after the `Animated` callbacks; a
followed field that handlers set later in the frame is caught by `updateAnimationTargets`,
which puts the shown value back, so the frame never shows the new value before the move.
Animations inside a `Hidden` subtree still move when frames come but ask for none; a
deleted entity's animations go with it.

**Layout owns what it places.** Layout writes the position of every laid-out child (and
the size of laid-out boxes) whenever it lays out their root, which undoes an animation of
those fields. Animate entities that are `Floating` or not inside a `LayoutContainer` (as
the sandbox's markers and [Animating values](#animating-values) do), or fields layout
does not write (rotation, scale, colors). For the moves layout itself makes there is
`LayoutTransition`.

#### `LayoutTransition`

**data** · `ecs/animation.hpp`

On a `LayoutContainer`: when layout moves or resizes its children (one was added, removed, shown, hidden or
reordered, one got another size, the gap or the direction changed), they ease to their new places and sizes
instead of jumping.

```cpp
plum::spawn(window, plum::LayoutContainer{.gap = 4}, plum::LayoutTransition{});
```

| Field | Type | Default | Meaning |
|---|---|---|---|
| `seconds` | `float` | `0.25` | How long a move takes. `0`: no transition. |
| `ease` | `Easing` | `ease::outCubic` | Its curve (see above); only from code, not in template files and the Inspector. |
| `sizes` | `bool` | `true` | `false`: only places ease, and a child that gets another size has it at once. It then lies over its neighbours until they have made room. |

It works with rows, columns, wrapped lines and grids, with the rows of [`bindEach`](#lists-bindeach), and in
containers inside each other. A change on the way starts over from where, and how large, each child is seen,
without a jump. The gap between a child that grows and the next one stays the same all the way.

`Transform2D::position` and `LayoutRect::size` are the new ones from the start. What is on the way is what is
seen: `WorldTransform2D` and `seenSize(entity)`, and with them everything that goes by them, such as the
pointer, `toLocal`, screen readers, the focus ring, and popups and tooltips at an entity. Scrolling to an
entity (`scrollIntoView`, the focus) goes to its new place, and how far something scrolls is known at once.

What is **in** a child that changes its size is laid out once, for the new size, and does not move in it. A
panel that grows uncovers it: until then it is cut off at the edges that are still coming, though the panel
does not clip otherwise. An image fills what is seen of its entity. The entity's own text stands in its place
at once when the entity is as wide as its text, so a number at the right edge that gets longer is uncovered
from the right to the left; in an entity with room of its own it keeps to the edges that are seen.

To compare the pointer with an entity in your own code, use `seenSize(entity)`, not `LayoutRect::size`.

**Not eased:**

- The first place of a child: a new one, one that was `Hidden`, one that comes from another container. What
  changes while the container is hidden is in its place when it is shown.
- Scrolling. For a list that scrolls put the component on the entity with the `ScrollContainer`. If the rows
  are in a container inside it, put it on both: when rows go at the end of the list, the scroll container
  moves its content, and that is a move of its child.
- A child while it is dragged. Let go, it eases to its place from there, as after a drop in
  [`ReorderableChildren`](#reorderablechildren).
- What another size of the window or of the container moves, such as tags that wrap to other lines while the
  window is resized. A container that grows because of what is in it is not meant.
- What the user resizes with a `ResizeHandle` or the divider of a `SplitPane` or of a table's column: it stays
  under the pointer. For
  a grip of your own, call `skipLayoutTransitions(world)` where you set the size: what the next layout changes
  is in its place at once.

It needs the time `UiInput::seconds` gives; frames are asked for only while something moves.

#### `AnimationFinished`

**event** · on the animated entity · `{field}`: the id of the field (`event.is(field)`
compares). A `Tween` or `Keyframes` ended, or a `Transition` or `Spring` arrived. Not for animations that
were stopped or replaced. A handler may start the next animation (chaining).

#### `Animated`

**data** · `ecs/animation.hpp`

Per-frame behavior of one entity, written where the entity is built: a label showing a
live value, motion the animations above do not cover. `updateAnimations` calls every
`update` once per frame, in no particular order; a callback may change any component, its
own included, or delete entities.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `update` | `std::function<void(flecs::entity, const AnimationTime&)>` | empty | Called with the entity and the time. |
| `paused` | `bool` | `false` | Not called, and asks for no frames. An `Animated` that is not paused asks for a frame every frame (see [On-demand frames](#on-demand-frames)), except inside a `Hidden` subtree. |

`AnimationTime{seconds, delta, frame}`: the `seconds` given to `updateAnimations`, the
seconds since the previous call (0 on the first) and the number of earlier calls.
`seconds` is a `double`: a `float` counts in steps of 8 ms after a day and 62 ms after a week,
which shows in a program left open. For motion that repeats, `time.phase(period)` is how far
into its cycle it is, 0 to 1, as a `float`. The
world singleton `AnimationClock` keeps the last time.

### State and bindings

`core/state.hpp`, `ecs/bindings.hpp`, `ecs/ui_thread.hpp`. Application state the UI
follows: a setting shown by a checkbox, a context menu and a summary line, a download's
progress shown by a bar and a label. Instead of observers that copy a value into every
widget showing it, the value lives in one `State`, and **bindings** keep the widgets,
labels and the State equal. `UiSystem::update` runs them before layout and again after the
frame's events (`updateBindings(world)`), so every change shows in the frame it was made.
They are optional: the widgets' events (`Toggled`, `ValueChanged`...) stay as they are.
The recipe [Settings kept in States](#settings-kept-in-states) shows them together.

#### `State<T>`

**value handle** · `core/state.hpp` (plain C++, no ECS)

| Member | Meaning |
|---|---|
| `State<T>{value}` | A new value. Copies of the handle **share** it (like a `shared_ptr`): capture states in lambdas by value. |
| `get()` | The value. Inside a binding the read is recorded, so the binding runs again when the State changes. |
| `peek()` | The value without recording a read. |
| `set(value)` | Stores it; returns whether it changed (for types with `==`, an equal value changes nothing). `const`, like everything on the handle. |
| `mutate(fn)` | Changes the value in place (`fn(T&)`); always counts as a change. |
| `version()`, `sameAs(other)` | A counter that grows with every change; whether two handles share one value. |

#### Binding functions

`ecs/bindings.hpp`. Bindings live in the `Bindings` component of their entity and end with
it. Create them where the entity is built, not inside an event handler (the first binding
adds a component).

| Function | What it keeps in step |
|---|---|
| `bind(entity, &C::field, state)` | **Two-way.** The component's field shows the State (applied first, when the binding is new); a change of the field (the user clicked, dragged, typed) is written to the State. When code sets the State and the user changes the widget in the same frame, the State wins. Any field whose type has `==`: `&Checkbox::checked`, `&ToggleSwitch::on`, `&RadioGroup::selected`, `&Slider::value`, `&NumberField::value`, `&Dropdown::selected`, `&Tabs::selected`, `&ColorPicker::color`... |
| `bindText(entity, fn)` | The entity's `TextVisual` text (a `makeButton` button: its label's) is `fn()`. |
| `bindShown(entity, fn)` | The entity is `Hidden` while `fn()` is false. |
| `bindWith<C>(entity, fn)` | `fn(C&)` updates component `C` (added if missing), then it is marked modified: for fields `bind` cannot reach, e.g. `MenuItem::checked`. |
| `effect(entity, fn)` | `fn(entity)` runs: anything a State should drive (several components, saving a setting, a report). It may set other States; their bindings run in the same update. |
| `bindEach(container, items, key, makeRow)` | **Keyed list.** The container's children follow a `State<std::vector<T>>`: one row per item, matched by `key(item)`. See [Lists](#lists-bindeach) below. |

`bindText`, `bindShown`, `bindWith` and `effect` are **computed**: each run records the
States it read with `get()`, and the binding runs again only when one of them changed
(reads are collected anew each run, so a State read only in one branch is followed only
while that branch runs). Bindings that keep changing each other stop after 8 rounds per
update.

**Event handlers and bound widgets.** A widget's own event (`Toggled`, `ValueChanged`) is
delivered before its State follows (in the bindings pass after the events), so a handler of
that event still sees the old State: read the event there, or react to the State with
`effect`.

#### Lists: `bindEach`

**binding** · `ecs/bindings.hpp`

```cpp
plum::bindEach(container, items, [](const Item& i) { return i.id; },
                 [](flecs::entity container, plum::State<Item> item) { return makeRow(container, item); });
```

One row per item of `items` (a `State<std::vector<T>>`). When the list changes, the
binding compares keys (`key(item)`: an id, a name, anything hashable with `==`): rows of
new items are made by `makeRow`, rows of items that are gone are deleted, and the rest are
**moved, not rebuilt**, so a row keeps its focus, its scroll position or a half-typed text
when the list is sorted or an item is inserted above it.

- `makeRow(container, item)` or `makeRow(container, item, index)` creates the row and
  returns it (it is made a child of `container` if it is not one; return an empty entity
  for an item that gets no row). `item` is a `State<T>` holding the row's item: the binding
  sets it when the item changes, so the row's own bindings (`bindText(row, [item] { return
  item.get().title; })`) follow, and rows whose items did not change do nothing.
  `index` (a `State<std::size_t>`) holds the row's position.
- A row may change its item (`item.mutate(...)` in a click handler): the change is written
  into the list before the next comparison, unless the list itself changed since the
  last update (then the list wins, as in `bind`). Deleting an item from a row's own
  button is safe: the row is deleted by the binding after the events.
- The rows stay together where the first of them was among the container's other children
  (a header before them stays before them). Equal keys are matched in order; changing an
  item's key gives it a new row.
- **The focus of a removed row** is lost with it, and the next Tab starts at the top of the window.
  Put the tag `FocusMovesToNextRow` on `container`, and it goes to the next row that stays, else
  to the one before, and there to the same control: after Enter on a row's "Remove" button the next
  row's has the focus. Rows that are `Hidden` or have nothing to focus are passed over. A
  `requestFocus` of the program's own wins. The tag works with `bindList` and `bindTable` too, also
  when the next item had no row yet.
- Rows are created in `updateBindings` and their bindings run in the same update; new rows
  are laid out in the frame the list changed.

The recipe [A list kept in a State](#a-list-kept-in-a-state) shows a to-do list. Every item
has a row; for hundreds of items and more use `bindList` with the same arguments: a
[`ListView`](#listview) makes only the rows in view.

#### Other threads: `UiPoster`

**helper** · `ecs/ui_thread.hpp`

The world, States and bindings belong to the UI thread (debug builds assert when a State is
used on another one). A worker hands its results over with a poster:

```cpp
const plum::UiPoster poster = plum::uiPoster(world);  // on the UI thread
std::thread([poster, progress] {                          // progress: a State<int>
  for (int step = 1; step <= 100; ++step) {
    doSomeWork();
    poster.post([progress, step] { progress.set(step); });  // runs on the UI thread
  }
}).detach();
```

`post(fn)` is safe from any thread; the functions run at the start of the next
`UiSystem::update` (`runPosted(world)`), in order. With on-demand frames the loop may be
asleep: `setUiWakeup(world, [window] { window->wake(); })` lets each post wake it
(`IWindow::wake()`: safe from any thread, ends `waitEvents()` and makes the next poll report
input, so a frame is drawn). The web build has no threads.

An exception from a posted function leaves `UiSystem::update`. What was posted after it is not lost: it
stays, in order, for the next update, and the function that threw is not run again. The rest of that update
does not happen, and the frame's input is gone. A program that wants to go on catches around `update`,
inside its frame callback, and calls `draw` all the same: the window then shows the UI as it was. Uncaught,
the exception ends `Application::run`, which can be called again.

A worker may go on when the program ends, as the detached one above. The end of the world drops what
was posted and not run, on the UI thread, and ends the waking; what is posted later is not run, and is
destroyed on the worker. The window must live until then: declare the world after what makes the
window (the injector), so that it goes first, or call `setUiWakeup(world, {})` before the window goes.
When that returns, no worker is still in the old function. The function itself must neither post nor
call `setUiWakeup`.

### Undo and redo

**service** · `core/undo.hpp` (the stack, no ECS), `ecs/undo.hpp` (fields, shortcuts)

An `UndoStack` holds steps; a step is the changes of one user action ("Move Button": every
frame of a drag), undone and redone together. The application owns its stacks and decides
which part of the UI uses which (one per document or window); the Inspector will keep one
for its edits. The sandbox's layout panel records its volume and quality this way:

```cpp
plum::UndoStack history;                 // must outlive what uses it
plum::useUndoStack(panel, history);      // Ctrl+Z, Ctrl+Shift+Z / Ctrl+Y (Cmd on a Mac) inside the panel

const plum::State<float> volume{50.0F};
plum::bind(slider, &plum::Slider::value, volume);
slider.observe<plum::ValueChanged>([volume, &history](plum::ValueChanged& changed) {
  plum::setState(history, "Volume", volume, changed.value, true);  // a drag merges into one step
});
plum::bindText(undoLabel, [&history] { return "Undo " + history.undoLabel().get(); });
undoButton.observe<plum::Click>([&history](plum::Click&) { history.undo(); });
```

Record user actions (the widget's event), not every change of a value: undoing sets the
State back, the slider follows through its binding, and nothing records that again.

| Member or function | Meaning |
|---|---|
| `push(label, command, mergeable)` | Records a change already made as a step (or into the open group). A new step drops what could be redone. |
| `perform(label, command, mergeable)` | Makes the change (`command->redo()`), then records it. |
| `undo()`, `redo()` | One step back or forward (a step's commands are undone in reverse order); false when there is none, a group is open, or a command being undone or redone calls it. Changes recorded while undoing or redoing are ignored. When a command throws, what the step already did is put back, the position stays and the exception reaches the caller; the step can be tried again. |
| `beginGroup(label)`/`endGroup()`, `UndoGroup{stack, label}` | Everything pushed in between is one step; nested groups add to the outermost; an empty group adds nothing. |
| `endMerge()` | The next mergeable push starts a new step (see below). |
| `markClean()`, `clean()` | Marks the saved position: `clean()` is true while the stack is back there (for an unsaved-changes mark). |
| `setLimit(steps)`, `clear()` | Keep at most `steps` steps (0: no limit) by dropping the oldest; forget all. Called by a command being undone or redone, they act once its step is done. |
| `canUndo()`, `canRedo()`, `undoLabel()`, `redoLabel()` | `State`s for menus and buttons (`bindText`, `bindShown`, `bindWith`), kept current. |
| `UndoCommand` | Your own changes: `undo()`, `redo()`, and optionally `absorb(next)` to merge a later change of the same thing. |
| `setState(stack, label, state, value, mergeable)`, `StateChange<T>` | A `State` change as a step (nothing when the value is the same). |
| `recordChange(stack, label, state, change, mergeable)` | Calls `change()` and records what it did to `state` as a step, whether it set or mutated it (nothing when the value is as before): for functions that know nothing of undo. Copies the whole value; for large data write an `UndoCommand`. |
| `writeField(stack, label, entity, component, path, json, mergeable)`, `FieldChange` | A component field written by name (see [Reflection](#reflection-fields-by-name)) as a step; undo writes the old value back with the same rules. Nothing happens once the entity is gone. |
| `useUndoStack(scope, stack)` | The undo shortcuts inside `scope` (keys bubble up from the focused entity; with nothing focused they go to the root) undo and redo `stack`, in the world's shortcut style; every `UserAction` inside `scope` ends merging. |
| `undoShortcut(key, style)` | Whether a key is undo or redo: Ctrl+Z, Ctrl+Shift+Z, Ctrl+Y; on a Mac Cmd+Z and Cmd+Shift+Z. |

- **Merging** makes one step of a continuous change: a change pushed with `mergeable`
  joins the previous step when that step is still open and its last command `absorb`s it
  (`StateChange` and `FieldChange` absorb changes of the same State or field). A step stays
  open until a push that does not merge, an undo, a redo, `markClean()` or `endMerge()`;
  `useUndoStack` ends it at every separate user action inside its scope (a `UserAction`:
  a press, a key press outside text fields, a screen-reader step), so a drag, a held key
  or a typing burst is one step and each click, key press or screen-reader step is its
  own. Report your own input devices with `emitUserAction(entity)` to get the same.
- **Any action can undo:** `undo()` and `redo()` are plain calls, for buttons, menu
  items, a gamepad button or a command line, besides the shortcuts.
- **Text fields** keep their own undo: a focused field takes Ctrl+Z for its text, and the
  stack gets the shortcut only when nothing below `scope` handled it.

### Templates

**data** · `ecs/templates.hpp`

A template is a named tree of entities made once; **instances** of it are ordinary
entities copied from it, and a change to the template reaches them. See the recipe
[Templates](#templates-one-tag-many-instances).

```cpp
const flecs::entity card = plum::makeTemplate(world, "Card", plum::LayoutContainer{...}, plum::surface(...));
plum::makeLabel(card, "Title").set<plum::Part>({"title"});       // its contents: spawn as usual
const flecs::entity first = plum::instantiate(list, card);       // or instantiate(list, card, floatingAt(...))
plum::part(first, "title").ensure<plum::TextVisual>().text = "First";  // the instance's own value
plum::writeField<plum::BoxVisual>(card, "color", R"({"x":1,"y":0,"z":0,"w":1})");  // every card follows
```

| Component | Kind | Meaning |
|---|---|---|
| `Template` | tag (engine) | On a template's root, made by `makeTemplate`. |
| `InstanceOf{node}` | written by `instantiate` | On every entity of an instance: the template entity it was made from. Copies (`cloneSubtree`) keep it, so a copy of an instance is one too. |
| `Part{name}` | data | Names a template entity for code: `part(instance, "name")` finds the instance's. |
| `TemplateSource{directory, file}` | written by `defineTemplates` and `watchTemplates` | On the root of a template from a [folder of files](#a-folder-of-template-files): its file. |
| `TemplateOverrides{fields}` | written by the template sync | The fields (`OverriddenField{component, field}`) an instance entity kept when its template changed them. |

| Function | Meaning |
|---|---|
| `makeTemplate(world, name, components...)` | A new template (invalid when the name is taken) with `components` on its root (`compose`). It is a hidden flecs prefab under `plum.templates`: its contents are made with `spawn(template, ...)`, `makeLabel(template, ...)` and the like, and the engine's systems, layout and widgets never run on it, so it holds a widget's component (`Checkbox{...}`), not the parts the widget makes. |
| `findTemplate(world, name)`, `templatesOf(world)`, `templateScope(world)` | A template by name; all of them in the order made; the scope entity that holds them. |
| `instantiate(parent, template, components...)` | An instance (with its [behaviors](#behaviors) run) as the last child of `parent`: copied by the rules of [`cloneSubtree`](#copying-an-entity-with-its-subtree) (root without a name, references inside the template pointing into the instance), each entity marked `InstanceOf`; `components` go on its root. Works in event handlers. Into a template's entity it makes a nested instance. Invalid when the template would end up inside itself (also through other templates). |
| `makeTemplateFrom(source, name, makeInstance)` | A new template with a copy of `source`'s subtree: an entity of the scene, or a template to duplicate (a variant's copy is a variant of the same base). Instances of other templates in it become nested instances; `Persist` is left out. With `makeInstance` the source becomes the first instance in place, keeping its handlers and state. Invalid when the name is empty or taken. |
| `makeVariant(world, name, base, components...)` | A [variant](#variants-a-template-based-on-another) of the template `base`, with `components` on its root. Invalid when the name is taken or `base` is no template. |
| `makeVariantFrom(instance, name)` | A variant with what `instance` (an instance's root in the scene) changed, added and removed; the instance becomes its first one, in place, keeping its handlers, state, position and part name. |
| `baseOf(template)`, `variantsOf(template)` | The template a variant is based on (invalid for others); the direct variants of a template. |
| `changesOf(instance)` | What an instance or a variant does differently from its template, as `TemplateChange{kind, entity, component, field, node}`: a field, a component added or removed, an entity added, removed or moved. What a widget gives the entity it is on (a slider's `Interactive`) is none until somebody changes it. For tools: it compares every field. |
| `applyChange(change)`, `applyChanges(instance)`, `applyProblem(change)` | [Apply to template](#apply-to-template-a-change-becomes-the-templates): passes one change, or all, on to the template; why one cannot be. |
| `removedParts(entity)`, `restorePart(instance, node)` | The template's children an entity of an instance (or variant) lacks; puts one back in its place. |
| `restorePlace(entity)` | Puts an entity that an instance (or variant) has from its template and moved back where the template has it; it follows the template again. False when the parent it had is missing here, or is inside of the entity now. |
| `copyIntoTemplate(source, parent)` | A copy of `source` as the last child of a template's entity: nested instances stay instances, a template becomes a nested instance, part names already taken get a number. Invalid outside templates and when a template would contain itself. |
| `renameTemplate(template, name)` | Another name; false when empty or taken. Instances and templates that use it follow, `findTemplate("old name")` in code does not. |
| `instancesOf(template)`, `usesTemplate(template, other)` | The instances in the scene; whether a template is or contains `other`. |
| `templateChanged(entity)` | Marks the template holding `entity` as changed. `writeField` on a template's entity does it (the Inspector's edits, their undo), and so do `placeBefore`/`placeAfter`; after `set<C>()`, `spawn`, `destruct` or `child_of` on a template's entities in code, call it. |
| `syncTemplates(world)` | Brings the instances of changed templates up to date; `UiSystem::update` calls it at the start of the frame and after the event handlers (changes there show in the same frame). Not from event handlers. |
| `part(instance, "name")`, `part(instance, "save.label")` | The instance's entity marked `Part{name}`; nested instances' parts only through a dotted path. Works on a template too. |
| `partPaths(instance)` | Every path `part` finds something by, in the order of the tree. For tools. |
| `templateOf(entity)`, `instanceRoot(entity)`, `isTemplateEntity(entity)` | The template an entity was made from; the root of its instance; whether it belongs to a template. |
| `isOverridden<C>(entity, field)`, `revertOverride<C>(entity, field)` | Whether a field differs from the template (recorded, or another value now; a position layout wrote is none); give it the template's value again. |

What a sync does, per template entity and instance entity:

- **Values:** a field (a described member of an editable component, see
  [Reflection](#reflection-fields-by-name)) the template changed is written into instances
  that still have the template's old value; an instance with another value keeps it and the
  field is recorded as overridden, also if the template later comes to the same value.
  Values of components nobody described are copied when the component is added but do not
  follow.
- **Components** added to or removed from a template entity are added (with the template's
  value, references to the template's entities pointing at the instance's) or removed in the
  instances.
- **Entities** added to, removed from, moved within or reordered in the template are added,
  removed (with what the application put under them), moved or reordered in every
  instance; entities the application added to an instance stay where they are.
- **Entities an instance (or a variant) moved** itself, to another parent or among their siblings,
  stay there: its place wins over the template's, as its values do (`changesOf` lists it,
  `restorePlace` ends it). They still get the template's values, and go when the template's
  entity goes. When the parent they were moved to goes, they return to the template's place. A
  move in the template that would put an entity into itself in one instance (where the
  two are the other way round) is not made there, and a [message](#messages-of-the-engine) says so.
- **Nested templates:** an instance inside a template is part of that template; a change of
  the inner template reaches it, which counts as a change of the outer one, whose instances
  follow in the same sync. The outer template's values for the inner instance (a toolbar's
  "Save" label) are overrides there.
- A deleted template leaves its instances as plain entities, and its variants as templates of
  their own.
- **Change what the engine derives from:** a field the engine writes in instances from
  another component (`BoxVisual::color` under `Themed`) differs from the template's raw
  value, so a template change of it meets "another value" and is kept as an override.
  Change the source instead (`Themed::box`), as the recipe does.

#### Apply to template: a change becomes the template's

What was tried out in one instance (or in a variant) can become the template's, so that
every other instance gets it:

```cpp
for (const plum::TemplateChange& change : plum::applyChanges(card)) {  // or applyChange(one of changesOf(card))
  std::printf("stays the card's own: %s\n", plum::applyProblem(change).c_str());
}
```

- It goes to the **nearest** template: from an instance of a variant to the variant, from a
  variant to its base, from an instance inside a template to the template it was made from. Apply
  again there to go on.
- **All kinds** of `TemplateChange`: a field's value, a component added or removed, an entity
  added, removed or moved. An added entity stays what it is, with its handlers, and becomes the
  instance's entity of the template's new one, which stands in the same place; a part name
  the template has already gets a number, in both. Other instances get copies, without the handlers.
- The other instances follow as after any change of the template: except where they have a
  value of their own (what the template loses, they lose with what was done to it). The
  instance it came from counts as unchanged there and follows the template again.
- References to the instance's entities become references to the template's.
- **Not applied**, with a sentence from `applyProblem`: what refers to an entity the template
  does not have, or was moved into one (apply that one first, or all at once), the removal of an
  entity that something was moved out of here (apply the move first), an entity that would put the template
  into itself, `Persist` (every instance would be saved under one key), and what an instance
  has because of where it is used: `Transform2D`, `Floating` and `Part` on its root.
- Like every change of a template it lasts until the program ends, unless the template is saved:
  `dev::saveTemplate` (the Inspector's **Save**) writes its file. A template made in code can take
  changes too; saving gives it a file, or the code has to be changed.
- Not from event handlers: use `afterEvents`, as the sandbox does (Gallery, Templates, **Apply**).
  Undo is the [Inspector](#dev-mode-and-the-inspector)'s, which has buttons for all of this.

#### Variants: a template based on another

A variant is a template that follows another one, its **base**, except for what it changes:
a danger button that gets every later change of the button but keeps its own color. See the
recipe [Variants](#variants-one-template-based-on-another).

```cpp
const flecs::entity danger = plum::makeVariant(world, "DangerButton", button);
plum::writeField<plum::Themed>(danger, "box", R"(["Danger"])");          // changes a value
plum::spawn(danger, plum::TextVisual{.text = "!"}, plum::Part{"mark"});  // adds an entity
plum::part(danger, "icon").destruct();                                   // removes one
plum::templateChanged(danger);  // after spawn and destruct, when there are instances
```

- It can change, add and remove anything at any depth, also inside nested instances
  (`part(danger, "save.label")`). What it did stays when the base changes; the rest follows,
  in the same sync, as do the instances of the variant.
- Instances of a variant are instances of the variant, not of the base: `templateOf` gives
  the variant, `instancesOf(base)` does not list them. A variant can be the base of others.
- `makeVariant(world, name, base, Themed{...})` replaces whole components, as `instantiate`
  does: fields left at their defaults are the variant's own values too. Change a single
  field with `writeField` or `ensure`.
- A child the variant adds stays before the base's child that follows it, and at the end
  when none does, whatever the base inserts. (The same holds for children a template adds to
  an instance nested in it; children the application adds to an instance in the scene keep
  their position by count.)
- **Cost:** none for using one. A variant is a complete template, so making an instance of
  it, laying it out and drawing it cost what they cost for a plain template. A change of the
  base is synced into each variant once; each variant takes the memory of one more template.

#### Template groups: other versions for a theme

`ecs/template_groups.hpp` · **experimental**, see [What stays compatible](#what-stays-compatible)

A theme's colors and radii reach everything by themselves. A **template group** is for themes
that need another structure: it holds other versions of templates, which are shown while the
group is enabled. See the recipe
[Template groups](#template-groups-a-theme-that-builds-things-another-way).

```cpp
const flecs::entity group = plum::makeTemplateGroup(world, "Medieval");       // priority 0
plum::makeGroupTemplate(group, "Button", plum::LayoutContainer{...});         // built anew, or
plum::makeGroupVariant(group, plum::findTemplate(world, "Dialog"));           // a variant of the regular one

plum::setThemeTemplateGroups(world, "Castle", {"Medieval"});  // enabled while the theme is used
plum::enableTemplateGroup(group);                             // or by the program
```

In [template files](#template-files) a version names its groups itself, one or several, and
lies in the same folder as the others:

```cpp
// PLUM template 1
variant("Button", "Button", groups("Medieval", "Fantasy"),    // button.medieval.plum
  with<&Themed::radius>("", ThemeRadius::None))
```

Groups that do not exist yet are made for the files, with priority 0 and not enabled; the
program sets another priority with `makeTemplateGroup(world, "Medieval", 5)`, before or after
the files are read.

| Function | Meaning |
|---|---|
| `makeTemplateGroup(world, name, priority)` | The group of this name with this priority (0 when left out); a new one, not enabled, when there is none. Groups stay as long as the world. |
| `findTemplateGroup(world, name)`, `templateGroupsOf(world)` | A group by name; all of them in the order made. |
| `enableTemplateGroup(group, enabled)`, `isTemplateGroupEnabled(group)` | The program's own switch; whether the program **or** the theme in use enables the group. |
| `setThemeTemplateGroups(world, theme, names)` | The groups that go with a named theme (`ecs/themes.hpp`, `NamedTheme::templateGroups`). |
| `setTemplateGroupPriority(group, priority)`, `renameTemplateGroup(group, name)` | Change a group; a new name goes into the themes that name it, and into the files of its versions when they are saved. `group.get<TemplateGroup>()` has its priority and whether the program enabled it. |
| `makeGroupTemplate(group, name, components...)` | The group's version of the template `name`, filled like any template. |
| `makeGroupVariant(group, regular, components...)` | The group's version as a [variant](#variants-a-template-based-on-another) of the regular template: what it does not change follows that one. In a file: `variant("Button", "Button", groups("Medieval"), ...)`. |
| `defineTemplates(world, folder, group)` | A [folder of files](#a-folder-of-template-files) as versions of the group. Define the regular templates first. |
| `findGroupTemplate(group, name)`, `groupTemplatesOf(group)`, `groupsOfTemplate(template)` | A group's versions; the groups of one (none for regular templates). `findTemplate` and `templatesOf` give regular templates only. |
| `shownTemplate(template)` | The version that instances are made from now. |
| `templateGroupProblems(world)` | What is wrong as sentences: versions that cannot be shown, enabled groups of equal priority with a version of the same template, a group a theme names that does not exist; each is also reported once as a message. |

- **Which version is shown:** the one of the enabled group with the highest priority that has
  one, else the regular template, whatever the priority. Of equal priorities it is the first
  group by name, and `templateGroupProblems` says so: give one a higher priority. It does not
  depend on the order in which groups were made or enabled.
- **A version can be for several groups**, and is shown when the group that wins is one of
  them. A group has one version of a template: a second one is an error of its file.
- **Every version needs a regular template** of its name. Code and other templates name that
  one: `instantiate(panel, button)` makes an instance of the version shown. Without a regular
  template a version is not shown, and `templateGroupProblems` says so.
- **When:** at the start of the next `UiSystem::update` (`syncTemplates`), all changes at
  once, however many groups were enabled or disabled. Turning one group off and another on is one switch.
- **What instances keep:** the entities both versions have, found by their `Part` names (else
  by equal contents or place), stay the same entities with their event handlers and state,
  also when they sit somewhere else in the other version. Values an instance changed, and
  what the application added to it, stay. **What the other version lacks is deleted**, and
  with it what an instance changed on it or attached to it: it comes back as the template has
  it. So give parts the same names in all versions, and put code into
  [behaviors](#behaviors), which run again when their parts changed.
- Components without a description keep their value, as with any template change.
- Templates that contain or are based on one that is switched follow, too, and lose nothing:
  what they changed on parts that are missing for the moment is there again afterwards.
- `templateOf(instance)` is the version it is made from at the moment; `instancesOf` works on
  a version (`instancesOf(shownTemplate(button))`).
- **In the Inspector** groups are made, filled and enabled in the *Templates* tab, and chosen
  for a theme in the *Theme* tab ([Dev mode](#dev-mode-and-the-inspector)). A group's versions
  are listed as `Medieval / Button`; edits, Save and changed files go to the version they are of.
- **Files** hold definitions: `writeTemplate` and Save write a template that contains switched
  ones with the regular ones, whatever is shown, and copies of it (`makeTemplateFrom`) start
  from those too.
- **Cost:** nothing while nothing is switched. A switch costs what a template edit of that
  size costs, for every instance. For 100 instances of 12 entities about 0.5 ms when a value
  differs and 9 ms when the structure does (release, M-series Mac), before layout. Fine for a
  theme chosen in a menu; do not switch large screens in the middle of an animation.

### Behaviors

**data** + **function** · `ecs/behaviors.hpp`

A template says how something looks; what it does is code. A **behavior** is such code,
registered under a name with a contract: the parts it needs. A template names its
behaviors, and each runs once for every instance. See the recipe
[Behaviors](#behaviors-code-behind-a-template).

```cpp
struct SearchParts {                                  // the contract: only PartRef members
  plum::PartRef field{"field"};
  plum::PartRef go{"actions.go"};                     // a part of a nested instance
  plum::PartRef clear{"clear", plum::PartRef::Optional};
};
plum::behavior<SearchParts>(world, "search", [](flecs::entity search, const SearchParts& parts) {
  parts.go->observe<plum::Click>([field = parts.field.entity](plum::Click&) { ... });
  if (parts.clear) { ... }                            // an optional part may be missing
});
// in a template file: node("Search", Behaviors{.names = {"search"}}, ...)
const flecs::entity search = plum::makeTemplate(world, "Search", plum::Behaviors{{"search"}}, ...);
plum::instantiate(panel, search);                     // the behavior has run on return
```

| Component | Kind | Meaning |
|---|---|---|
| `Behaviors{names, aliases}` | data | The behaviors of the entity, usually a template's root; they find their parts below it. `aliases` (`PartAlias{name, part}`): which part is meant where the code asks for `name`, see below. Also works on an entity of no template, and on one instance (`instantiate(panel, search, Behaviors{{...}})` replaces the template's list). |
| `BehaviorsOff` | tag | Behaviors on the entity and below do not run and report nothing: for previews. Set it before the instances are made. |
| `BehaviorErrors{messages}` | written by the engine | On an entity some of whose behaviors cannot run: why. Shown in the Inspector; gone when all run. |

| Function | Meaning |
|---|---|
| `behavior<Contract>(world, name, run)` | Registers `run(entity, const Contract&)`. `Contract` is a struct whose members are all `PartRef{"name"}` or `PartRef{"name", PartRef::Optional}` (an empty struct: no parts). A `PartRef` converts to its entity, and `->` calls the entity. False when the name is empty or taken. Register before making instances; those made earlier get it in the next frame. |
| `behaviorProblems(entity)` | The missing parts and unknown names (`BehaviorProblem{entity, behavior, part, message}`) at `entity` and below. Works on a template, so a test or the start of the application can check that templates and code fit: `for (auto t : templatesOf(world)) behaviorProblems(t)`. |
| `behaviorNames(world)`, `behaviorParts(world, name)` | What is registered, and the parts of a contract (`BehaviorPart{name, optional}`), for tools. |
| `behaviorPart(entity, name)` | The part the behaviors of `entity` get for `name`, its aliases counted; invalid when there is none. `part(entity, name)` knows no aliases. |
| `updateBehaviors(world)` | Runs behaviors that are due; `UiSystem::update` calls it after `syncTemplates`. |

- **When:** at the end of `instantiate`, after the components given to it are set; values the
  code changes afterwards (`part(made, "name")...`) come later. Instances made in event
  handlers, copies (`cloneSubtree`) and entities given `Behaviors` get theirs in the frame's
  update. Inner instances come before those around them. Never on a template itself.
- **A missing part:** the behavior does not run at all, the entity gets `BehaviorErrors`, and
  the message goes to stderr once per template. It runs as soon as the part is there.
- **Parts with other names:** when a template, a variant for instance, has what the code needs
  under another name, an alias says so and nothing is renamed. In the Inspector, select the
  template (or the variant, or one instance): below the fields of its `Behaviors` are the
  parts the code asks for, those missing in red, each with a list of the parts there are. In
  a file:

  ```cpp
  variant("TotalCounter", "Counter",
    without("value"),
    with<&Behaviors::aliases>("", {{.name = "value", .part = "total"}}),
    node("total", TextVisual{.size = 24}))
  ```

  Both sides may be paths (`"actions.go"`, a part of a nested instance), `name` exactly as the
  contract has it. An alias holds for all behaviors of the entity and wins over a part of that
  name, also when the part it names is missing (the message then names the alias). The names
  of the base's behaviors and a variant's aliases are fields of their own, so the variant
  still follows the base's `names`; it has one list of aliases, its own or the base's.
- **Template changes while running** (a reloaded file, an Inspector edit): when an instance
  gets other parts or names, the behavior is detached and run again; other changes leave it
  alone. Detaching removes what the behavior added below its entity while it ran: event
  handlers, bindings (with the rows of `bindEach`) and entities. Components it set, and what
  it did elsewhere (a handler on the root, a posted task), stay. Its captured `State`s start
  anew: keep what must survive in a component of the instance, or in the application's data.
- Behaviors run outside event handlers, so they may create handlers and entities freely.

### Template files

**function** · `ecs/template_file.hpp`

A template can be written as a file: a small subset of C++ that is either compiled into the
application or read at run time. Both make the same template.

```cpp
// PLUM template 1
node("Card",                                          // the template's name
  LayoutContainer{.padding = glm::vec4{8}, .gap = 4.5F},
  node("title", TextVisual{.text = "Title"}),         // a child, Part{"title"}
  use("Button", "save",                               // an instance of another template
    LayoutItem{.pushToEnd = true},                    // a component on its root
    with<&TextVisual::text>("label", "Save"),         // a field of a part inside: an override
    at("label", Hidden{})),                           // more on a part inside
  node("grip", Draggable{}, link<&Draggable::target>("title")))  // refers to a part
```

A file can also hold a [variant](#variants-a-template-based-on-another): what it says is done
to a copy of the base, and the rest follows the base.

```cpp
// PLUM template 1
variant("DangerButton", "Button",                     // its name, and its base's
  without("icon"),                                    // leaves out a part
  without<Tooltip>("label"),                          // leaves out a component of a part
  with<&Themed::box>("", ThemeColor::Danger),         // changes a field
  before("label", node("mark", TextVisual{.text = "!"})),  // more entities, before a part
  node("badge", BoxVisual{.size = {8, 8}}),           // more entities, at the end
  move("label", ""))                                  // a part of the base elsewhere: here last in the root
```

Compiled in, the file costs no parsing and needs no file at run time (nor on the web), and
the compiler reports a misspelled field or a wrong type at its line in the file:

```cpp
using namespace plum;
using namespace plum::template_file;  // node, use, variant, at, with, without, before, move, moveBefore, link, groups, infinity
const auto card = defineTemplate(world,
#include "card.plum"
);
```

Read at run time, it can change without a build:

```cpp
const auto card = plum::readTemplate(world, text);
if (!card) {
  log("card.plum:" + std::to_string(card.error().line) + ": " + card.error().message);
}
```

| Word | Meaning |
|---|---|
| `node("part", ...)`, `node(...)` | An entity with its components and children; the string is its `Part` name (of the outermost one: the template's name). |
| `use("Template", "part", ...)` | An instance of a template that exists already; `""` for no part name. A component in it replaces the template's whole value. |
| `variant("Name", "Base", ...)` | Instead of the outermost `node`: a variant of the template `Base`, which exists already. Inside, everything that is allowed in `use`. |
| `groups("Group", ...)` | On the outermost `node` or `variant` only: the template is the version of these [template groups](#template-groups-other-versions-for-a-theme), not the regular template of its name. `use` and `variant` name regular templates. |
| `with<&C::field>("part", value)` | One field of a part of that instance (or variant), recorded as an override; `""` is the instance's root. |
| `at("part", ...)` | Components and children for a part inside that instance. |
| `without("part")`, `without<C>("part")` | Leaves out a part of that instance with all below it, or the component `C` of one (`""`: of the root). |
| `before("part", node(...), use(...)...)` | Adds entities beside a part, before it; those written without `before` come last. |
| `move("part", "parent")` | Puts a part of that instance into another part of it, as its last child; `""` is the instance's root. The part keeps this place whatever its template does with it. |
| `moveBefore("part", "sibling")` | Puts it beside another part, before it: another parent, another order, or both. |
| `link<&C::field>("part")` | Points an entity field (`Draggable::target`, `StateFrom::source`, `Button::label`...) at a part of the template, or a list of them (`PathThrough::points`) at several; `""` is the template's root. Written after the component. |

| Function | Meaning |
|---|---|
| `defineTemplate(world, node(...))`, `defineTemplate(world, variant(...))` | Makes the template of a compiled file. |
| `readTemplate(world, text)` | Makes the template a text describes. |
| `updateTemplate(template, text)` | Makes an existing template what a text describes, in place (`std::expected<void, TemplateFileError>`): its entities are found again by their `Part`, else by their contents or their place, so instances follow in the next sync and keep their overrides. What the text does not describe goes; event handlers and what files cannot hold stay. A variant can get another base, or become a template of its own and back (entities from the old base are then replaced). The name must stay the same, and whether it has `groups`; which ones can change. |
| `writeTemplate(template)` | `TemplateText{text, lost}`: the template as a file, with the fields that differ from their defaults, and one sentence for everything the file does not hold. |

What a file says is done in its order, and a path means what is there by then: to keep a part
of something the variant leaves out, `move` it out before the `without`. `move` and `moveBefore`
are refused, like the name of a missing part, when they would put a part into itself, out of
the instance it belongs to, or into another instance of the same template inside of
that one (nothing could tell their parts apart). A base that changes later can make a variant's
file wrong: when a part it names is gone or has another name there, reading it is an error
with the line, and a variant that is running stays as it is.

Both makers return `std::expected<flecs::entity, TemplateFileError>` (`{line, message}`; line
0 for compiled files): a taken name, a missing template or part, and for texts everything a
compiler would refuse. On an error nothing is made. Call them outside event handlers (or in
`afterEvents`).

What a file may hold, so that both ways accept it:

- Components with named fields in declaration order (`LayoutItem{.width = ...}`, not
  `LayoutItem{SizeRule::grow()}`); numbers, `infinity`, strings, `true`/`false`,
  enumerators, braced values and lists, `SizeRule::fit()`, `fixed(8)`, `grow()`, `percent(50)`;
  comments. An optional struct names its type: `.color = glm::vec4{0, 0, 0, 1}`.
- No expressions, variables or helpers (`surface(...)`, `makeButton`): they compile, but
  `readTemplate` refuses them. The same goes for fields without a description, such as
  callbacks and `PathVisual::path`.
- An application's components, described with `reflect<C>()`, by their qualified name
  (`game::Health{...}`).

`writeTemplate` does not keep comments. It lists as lost: components nobody described, event
handlers, entity names (parts are named by `Part`), references out of the template, and what
an instance or variant did with entities that have no `Part` to name them by (changed, moved or
removed one, put something before it), or whose name another part beside them has, too. For the former
`TemplateText::unnamed` has the entities, of the template they come from: with a `Part` there
(and that template saved too) nothing is lost. A variant is written as its
differences from the base only. Entities that others refer to and that have
no `Part` get a part name in the file.

#### A folder of template files

`ecs/template_folder.hpp` · CMake function `plum_add_templates`

An application's template files are best kept in one folder, which CMake compiles in as a
whole:

```cmake
plum_add_templates(my_app templates INCLUDES components.hpp)  # templates/**/*.plum
```

```cpp
#include "my_app_templates.hpp"  // made by plum_add_templates

for (const plum::TemplateProblem& problem : plum::defineTemplates(world, my_app_templates())) {
  log(problem.file + ": " + problem.message);
}
const flecs::entity card = plum::findTemplate(world, "Card");
```

- `plum_add_templates(<target> <directory> [NAME <name>] [INCLUDES <header>...])` gives the
  target the header `<name>.hpp` (default `<target>_templates`) with the function
  `const plum::TemplateFolder& <name>()`. `INCLUDES` are the headers with the application's
  components the files name. It comes with `find_package(Plum)`. Added and removed files are
  noticed by the next build; a changed file recompiles only itself.
- `defineTemplates(world, folder)` makes all of them, whatever order they need, and returns a
  `TemplateProblem{file, line, message}` for each file that made none. Each template's root
  gets `TemplateSource{directory, file}`.

#### Changing files while the application runs

`dev/template_files.hpp` (`Plum::dev`; builds with `PLUM_DEV_TOOLS`)

```cpp
plum::dev::watchTemplates(world, my_app_templates());  // after defineTemplates
```

From then on a template file saved in an editor changes the running template and its
instances, without a build. At the start the files in the source tree are taken too, so a
program built before a change shows it.

| Function | Meaning |
|---|---|
| `watchTemplates(world, folder, TemplateWatchConfig{interval, reloaded})` | Follows the folder's files. `reloaded` is called on the UI thread with a `TemplateReload{file, line, error, replacedChanges}` for each changed file; without it a line goes to stderr. |
| `saveTemplate(template, SaveOptions{force})` | Writes a template changed in the application back to its file; returns `TemplateSave{status, file, reasons, commentsLeft}`. A template without a file gets one in the first watched folder (`GalleryCard`: `gallery_card.plum`), a [group's version](#template-groups-other-versions-for-a-theme) in the folder of the regular template (`gallery_card.medieval.plum`). File names mean nothing to the engine. |
| `hasUnsavedChanges(template)` | Whether the template differs from its file (or has none yet). `false` for one from a folder that is not watched, such as a [library's](#widgets-in-a-library); `saveTemplate` does not write it either. |

- A file with an error leaves its template as it was, and is tried again when any file
  changes. A new file makes a template; a deleted one leaves its template.
- When a template changes, the files that use it are taken again, so an override of a part
  that went and came back is there again; a file that does not fit any more is reported.
- **The file wins:** it replaces changes made in the application that were not saved
  (`replacedChanges` tells).
- **Saving replaces only what changed** in the file's text: comments, line breaks, spaces
  and the way numbers and strings are written stay. A child that moved, among its siblings
  or to another parent, takes the comments in it, above it and behind it on its line along
  (to another parent only when it can be told from the others: by its part name, or by
  its contents). The new text is read again
  before it is written; if it does not make the same template, the file is written anew
  instead. An unchanged template is not written.
- Comments beside something that was removed stay in the file; `commentsLeft` lists them (the
  Inspector shows them). When something would be lost (comments inside what was removed, what
  files cannot hold, a change of the file that was not taken yet), `saveTemplate` returns
  `SaveStatus::Refused` with the `reasons` and leaves the file alone; `{.force = true}` saves
  nevertheless. `TemplateSave::unnamed` has the entities that lack only a `Part`.
- Call them outside event handlers (or in `afterEvents`). A thread looks at the files every
  `interval` (200 ms) and wakes a sleeping loop through `setUiWakeup`.
- Without dev tools, on the web, and where the source folder does not exist, nothing is
  followed or saved: the templates are the compiled ones. Builds with dev tools contain the
  source folder's path; others do not.

### Settings kept between runs

`settings/settings_store.hpp` (module `plum_settings`). Settings the user chose (sound on,
the theme, a volume) should be there again after a restart. `SettingsStore` keeps them:
string keys to text values, read when the program starts and written back as they change.
Keys are paths by convention (`audio/sound`, `window/main/size`). The design and what the
engine does *not* save (documents, game saves: the application's own) are in
`docs/design/persistence.md`.

The easy way is a **persistent State**: it starts with the saved value and every change is
saved. Bind it to widgets like any State:

```cpp
plum::SettingsStore& store = *injector.get<plum::SettingsStore*>();
const plum::State<bool> sound = plum::persistent(store, "audio/sound", true);
const plum::State<float> volume = plum::persistent(store, "audio/volume", 0.6F);
plum::bind(soundCheckbox, &plum::Checkbox::checked, sound);  // as in "Settings kept in States"
```

`persistent(store, key, fallback)` returns the saved value when there is one that can be
read, else `fallback` (which is not written until the State changes); a second call with
the same key and type returns the same State. `UiSystem::setSettings(&store)` makes every
`update` save the States that changed and write the store when it is due (below).

| `SettingsStore` member | Meaning |
|---|---|
| `value(key)`, `setValue(key, text)` | The text under a key (`optional`); store text (returns whether it changed: only a change counts as unsaved). |
| `get<T>(key)`, `set<T>(key, value)` | The same, converted by `SettingCodec<T>`. |
| `remove(key)`, `removePrefix(prefix)`, `keys(prefix)`, `clear()` | Forget values; list keys. |
| `forget()` | Forget everything, write that, and save nothing more in this run: the next start begins with the defaults (a "reset layout" command; without stopping, the UI's values would be saved again in the next frame). |
| `track(key, state)`, `sync()` | What `persistent` uses: `sync()` writes tracked States whose version moved. |
| `flush()`, `flushIfDue(now)`, `dirty()` | Write the changes now; write once the backend's delay has passed since the first unsaved change (returns the seconds left). A write that fails is tried again every 10 seconds (`dirty()` stays true). The destructor writes what is left. |
| `location()` | Where the values go (a path, `localStorage: name`, empty: memory only, also when what is saved cannot be read: it is left alone and this run saves nothing). |

**Where they are kept.** Only programs that opt in keep settings between runs:
`SettingsConfig{.saveBetweenRuns = true}`. Without it no file is made and nothing is
written to `localStorage`; the store still holds values for the run, so `persistent` and
`Persist` work the same way (they just start fresh every time). With it,
`getSettingsComponent()` picks the backend:

- Desktop: the file `settings.txt` in a per-user directory named after
  `SettingsConfig::application` (`~/Library/Application Support/<app>/` on macOS,
  `$XDG_CONFIG_HOME/<app>/` or `~/.config/<app>/` on Linux, `%APPDATA%\<app>\` on Windows), or
  `SettingsConfig::path`. Writes wait one second after the first change (a window dragged
  for a while writes once) and go to a temporary file that is renamed over the old one, so a
  crash while writing keeps the previous settings. An empty file `settings.txt.lock` next to it
  lets copies of the program take turns; leave it there.
- Web: one `localStorage` item named `<app> settings`, written at once (a closing tab runs
  no more code).
- `PLUM_SETTINGS_PATH=<file>` overrides the file (and saves there even without the opt
  in); `PLUM_SETTINGS_PATH=none` keeps
  everything in memory (a fresh start that saves nothing; tests). A store made without a
  backend (`SettingsStore store;`) is memory only too.

The file is text, one `key=value` per line (backslashes, newlines and `=` in keys are escaped
with a backslash), so it can be read and edited by hand; lines it cannot read are skipped, and a value
that no longer decodes gives the fallback.

**Several copies of the program**, or several browser tabs, share the settings. A write reads
what is saved now and changes only the keys this copy set or removed, so nobody's changes are
lost; for the same key the last change wins. A running copy does not see what the others change,
the next start does. `forget()` and `clear()` forget what the others saved too, and what
they change afterwards is saved again.

**Value types.** `SettingCodec<T>` converts values: built in for `bool`, integers, floating
point, `std::string`, enums (their number), `glm` vectors (`"120 80"`) and
`std::vector<std::string>` (`"General,Paths,"`). Specialize it for your own types:

```cpp
template <>
struct plum::SettingCodec<Volume> {
  static std::string encode(const Volume& v) { return SettingCodec<float>::encode(v.db); }
  static std::optional<Volume> decode(std::string_view text) {
    const auto db = SettingCodec<float>::decode(text);
    return db ? std::optional<Volume>{Volume{*db}} : std::nullopt;
  }
};
```

Keys are the application's contract with its saved files: keep them stable, and rename a
key to start afresh without what older versions saved under it.

**What a run does not use stays saved:** the place of a dialog that was not opened, or the
settings of a newer version when someone goes back to an older one. To clean up after things
that are gone (an entity removed in a new version, a renamed key), `remove` or `removePrefix`
the old keys, or call `removeUnused(prefix)`: it forgets every key under `prefix` that this
run neither read (`value`, `get`, `persistent`, a `Persist` entity restored) nor set
(`used(key)` tells). Call that once everything whose state is to be kept was made.

#### `Persist`

**data** · `ecs/persistence.hpp`. View state, the places the user left the UI in, comes
back after a restart for entities with `Persist{key}`: nothing is kept without it. Choose
one key per entity, stable across versions. With `ui.setSettings(&store, ...)`, each
update restores the entities that got `Persist` since the last one (before anything is
laid out or drawn, so nothing jumps) and saves the state of all of them at its end.

```cpp
const flecs::entity tools = plum::makeWindow(root, {.position = {20, 20}, .title = "Tools"})
                                .set<plum::Persist>({"windows/tools"});    // where it was dragged
tabs.set<plum::Persist>({"tools/tabs"});                                  // the page and the order
list.set<plum::Persist>({"tools/list"});                                  // how far it was scrolled
const flecs::entity palette = plum::makeNativeWindow(world, {.title = "Palette", .size = {260, 200}})
                                  .set<plum::Persist>({"palette"});  // place and size
```

| On | Kept under | Restored |
|---|---|---|
| `NativeWindow` | `key/position`, `key/size` (screen coordinates, logical pixels), `key/maximized`, `key/fullscreen` | Before its OS window is made: it opens in place (kept on screen, see [Native windows](#native-windows)), maximized or in full screen again. While maximized or in full screen the place and size it returns to stay saved (and while in full screen, whether it was maximized). |
| any entity layout does not place (`makeWindow` windows, `Floating` panels, entities whose parent is no `LayoutContainer`) | `key/position` (its `Transform2D` position) | At its first update; a window directly under the main root is kept inside the main window (at least 48 px of it), which may be smaller than last time. |
| `ScrollContainer` | `key/scroll` (where it is scrolled to, or heading) | Once its content is laid out and long enough to scroll that far (a list filled later, by a binding or a reply), in the frame that lays it out, so it never shows the top first. If that has not happened `kScrollWaitSeconds` (2 s) after it started waiting, it scrolls as far as the content goes then (the list is shorter than last time). Given up if the user or code scrolls first. `PendingScroll` marks a container still waiting. |
| `Tabs` | `key/selected` (the selected tab's key: `Tabs::keys`, else its label); with `reorderable` or `detachable` also `key/order` (the keys); with `detachable` the windows its tabs were torn off into: `key/detached/count`, and per window `key/detached/<i>/labels` (their keys), `selected`, `position`, `size` | At its first update. Matched by key: tabs not saved (new in this version) keep their order after the saved ones, saved keys that are gone are skipped. Pages move with their tabs. Torn-off tabs are torn off again (`detachTab`, then `moveTab` for more tabs of the same window) into windows at their saved place and size: build every page into the bar as usual, the engine moves them. A tab the user moved into this bar from another detachable bar of the same `group` is moved back here (`moveTab`), unless that bar's own saved order lists it too. A bar is never emptied (its last tab stays). With `rememberClosed` also `key/closed`, the keys of the tabs the user closed: built as usual, they are closed again (see [closed tabs](#closed-tabs)). |
| `TableView` | `key/widths`, `key/order`: what the user set, by the columns' keys (`TableColumn::key`, else the title); `key/scroll` | At its first update. Columns not saved (new in this version) come last, saved ones that are gone are skipped. |
| `ListView` (its own `ScrollContainer`), `TableView` with `fitRows` | `key/row`: the item at the top of the view and how far its row is scrolled out; pixels alone would depend on which rows were measured | Once some rows are measured, unless the user or code scrolled first. An item that is gone: `key/scroll` counts. |
| `TreeView` | `key/expanded`: the keys of the expanded items | At its first update. An expanded item whose children are not there yet (`hasChildren`) gets a `TreeToggled{key, true}` once it is shown, so the handler that loads them does so again, level by level. Of expanded keys that are no items the last 256 stay saved. |
| `ListView`, `TableView`, `TreeView` with `Persist{.key = ..., .selection = true}` | `key/chosen`, `key/current`: the keys of the chosen items and the current one | At its first update, without an event. If the scroll place is kept too (`Persist` on the `ScrollContainer`; a table does it itself), that counts, else the current item is scrolled into view. More than 1000 chosen items are not saved. Set the selection's `mode` when you make the widget, not later. |
| `TextField` | `key/text`: what was typed (a draft kept across a restart) | At its first update (no `TextChanged` is emitted). **Never for `password` fields**: nothing is saved, and a value saved under their key is neither read nor carried over. |
| `ResizeHandle` | `key/size`: the fixed size of its target along the grip's axes (0 for the other) | At its first update, within the grip's `min`/`max`. |
| `SplitPane` | `key/ratios`: the panes' shares | At its first update. |
| `DockSpace` | `key/layout`: its tree (splits with direction and shares, stacks with their tabs' keys and the selected key) | At its first update, around the stacks the application built: their tabs are matched by key and moved into a tree as saved (new stacks and splits; the built ones go). A tab not saved joins the stack of a tab it was built beside, else the first stack; saved keys that are gone are skipped. Windows torn off its stacks are not kept. With `rememberClosed` also `key/closed`, as for `Tabs`. |

- The main window has no entity: `ui.setSettings(&store, "window/main")` saves its
  position, size, maximized and full-screen state (not while minimized), and `restoredWindowConfig(store, key, config)`
  opens it from them (see [Setting up an application](#setting-up-an-application)).
  `saveWindowGeometry(window, store, key, placed)` does the saving for other `IWindow`s
  (`placed`: `IWindowSystem::placesWindows()`; without places a position saved before stays).
- **Items by keys that last.** Expanded and chosen items are saved by their keys, so a key has to
  mean the same item in the next run: a number of your data's (a database id), or a text. Entity ids
  do not, nor do keys that `itemKey` can only give to `std::hash` (types that are no number, enum
  or text).
- **One key per entity.** Two entities with the same key would overwrite each other's
  saved state; restoring the second prints a warning (`plum: Persist key "..." is on two
  entities`).
- `PersistRestored` (tag) marks entities whose state was applied; entities are saved only
  after that, so an entity made in the middle of a frame does not overwrite its saved state
  with its starting one.
- Keys of entities not made in a run are not written by it (see "Only what a run uses is
  written" above).
- On the web the store is `localStorage`: in-canvas native windows keep their places there
  too, and open with at least 48 px inside the page (it may be smaller than last time).
  Native windows on the desktop are kept on screen (see [Native windows](#native-windows)).

### Native windows

`ecs/native_window.hpp`. A dialog or tool panel can be a window of the operating system:
it can leave the main window, sit on another monitor and be moved and resized by the
user. With `ui.setWindowSystem(system, mainWindow)` (see
[Setting up an application](#setting-up-an-application)), every entity with
`NativeWindow` gets an OS window of its own; the entity is the root of that window's
scene (it has no parent).

```cpp
const flecs::entity palette = plum::makeNativeWindow(world, {.title = "Palette", .size = {260, 200}});
plum::makeLabel(palette, "Shown in a window of its own");
const flecs::entity sound = plum::spawn(palette, plum::Checkbox{.label = "Sound"});
plum::bind(sound, &plum::Checkbox::checked, settings.sound);  // States work across windows
palette.observe<plum::CloseRequested>([palette](plum::CloseRequested&) {
  plum::afterEvents(palette.world(), [palette] { palette.destruct(); });  // closes the window
});
```

| Field of `NativeWindow` | Meaning |
|---|---|
| `title`, `size` | The window's title and content size (logical pixels). Changes from code are applied; a size the user drags is written back. On a monitor with another scale it stays the same: the window gets more or fewer pixels. The window is kept at least as large as its content's minimum size (it grows when the content needs more, and the user cannot drag it smaller). An in-canvas window is `size` with its title row inside. |
| `position` | Top-left in screen coordinates; unset: a little in from the main window's corner. Follows the window when the user moves it (in-canvas windows: when dragged); set it to move the window. A window whose title bar ends up on no screen, or whose monitor is unplugged, is moved back onto one, and so is `position`. Neither read nor written on [Wayland](#wayland). |
| `resizable`, `decorated`, `floating` | The user can resize it; the window system's title bar and border; stays above all windows. |
| `ownedByMain` | Belongs to the main window (default): stays above it, follows it to the background and minimizes with it. On X11 the window manager decides what that means. |
| `maximized`, `fullscreen` | Maximized (macOS: zoomed) and in full screen (macOS: a Space of its own, as with the green title-bar button; elsewhere the whole monitor). Follow the window when the user changes them; set them to change the window. Ignored by in-canvas windows. |

- `makeNativeWindow(world, NativeWindow, NativeWindowStyle)` makes the entity: the theme's
  Window color fills the window, and its children are laid out in a column
  (`NativeWindowStyle`: padding, gap, align).
- Each window has its own pointer, hover, focus (one `Focused` entity per window; each
  window remembers its own), Tab order, scrolling and layout size: layout roots in it get
  its size as the available space, popups (dropdown lists, menus, tooltips) open and flip
  inside it, `keepInView` keeps windows inside it. `WindowViewport{size}` on every window
  root (the main root too) holds that size; `viewportOf(entity)` / `windowRootOf(entity)`
  (`ecs/window_viewport.hpp`)
  find it from any entity. `ui.focus(window)` is a native window's `FocusManager`,
  `ui.nativeWindow(entity)` its `IWindow`, `ui.nativeSurface(entity)` the renderer surface
  it is drawn into.
- **Closing.** The window's close button emits `CloseRequested{CloseReason::WindowButton}`
  on the entity; nothing closes by itself. Deleting the entity closes the window (from a
  handler of one of its own buttons, through `afterEvents`, like any window).
- **Modal dialogs.** `Modal` on a native window makes it application-modal: while it is
  shown, no other window takes pointer or key input (a press there brings the dialog to
  the front), and when it goes the main window gets the focus back (with the control it had
  focused). Inside, it works like any modal (focus starts at its first control,
  `closeOnEscape`).
- States and bindings are world-wide: a control in one window and one in another bound to
  the same `State` follow each other.
- **Screen readers.** With `ui.setAccessibility(access)`, each native window gets its own
  connection (`IAccessibility::forWindow(window, title)`: another AccessKit
  adapter) and its own tree, rooted at a window node named by its title; actions apply to
  that window's entities. A second `UiSystem` whose root is not the main window's scene
  (another world's windows, like the Inspector's) passes `AccessWindows::NativeOnly`: its
  native windows get connections, and the main window's tree stays the first one's.
- **Several worlds.** Each `UiSystem` handles the native windows of its own world; two of
  them can share one window system, main window and renderer (`setWindowSystem` on both,
  update and draw both each frame). Each takes only its own windows' input, an
  application-modal window blocks only its own world's windows, and the loop asks for the
  earlier frame of the two (`std::min` of their `nextFrameIn`). `shareAssets(from, to)`
  gives the second world the first one's image and font caches; `ui.windowSystem()`,
  `ui.mainWindow()`, `ui.accessibility()` and `ui.settings()` return what a `UiSystem` was
  given, for setting up the second one alike. Dev mode works this way.
- **In the browser** (and without a window system) there are no OS windows: a
  `NativeWindow` becomes a window inside the main one instead (`InCanvasWindow{title, close, grip}`: its title label, close button and resize grip):
  it moves under the main root (at `position` converted from screen coordinates, else
  staggered from the top-left), gets the look of `makeWindow` with a border, a title row
  whose × button sends the same `CloseRequested{WindowButton}`, is dragged by its
  background, resized by a grip in its bottom-right corner (unless `resizable` is off; never below its
  content's minimum) and stacks like other windows. It opens in front, as an OS window does: on
the highest `DrawOrder` layer in use, in front of the windows there. Title changes follow; `Modal` makes it an
  ordinary in-page modal. So the same code runs on the desktop and on the web; torn-off
  tabs open in such windows there.
- Moving an entity under another window's root moves it to that window.

### UI in a texture

**Experimental**, see [What stays compatible](#what-stays-compatible).

`ecs/ui_texture.hpp`. A UI can be drawn into a texture instead of a window: a screen in a
game's world, a turned or tinted panel, a small preview. An entity with `UiTexture` is the
root of a scene of its own, like a `NativeWindow`: it has no parent, its children are laid
out in its `size`, and it has its own pointer, focus and scrolling. States and themes are
the world's.

```cpp
const flecs::entity screen = world.entity();
plum::compose(screen, plum::UiTexture{.size = {240, 140}, .contentScale = 2.0F},
              plum::LayoutContainer{.padding = glm::vec4{12}, .gap = 8}, plum::surface(plum::ThemeColor::Window));
plum::makeButton(screen, "Open the gate");
// Where it is seen; any number of entities can show it.
const flecs::entity shown = plum::spawn(panel, plum::ShowsUiTexture{screen}, plum::Interactive{}, plum::TakesWheel{});
```

| Component | Fields |
|---|---|
| `UiTexture` (data) | `size`: logical pixels. `contentScale` (1): pixels per logical pixel; more for a texture seen enlarged or on a fine screen. Changing one makes the texture anew. |
| `ShowsUiTexture` (data) | `texture`: the `UiTexture`. Adds an `ImageVisual` and keeps its `image`; its `size` (the texture's, if zero), `tint`, `uv` and `slices` are yours. |

`ui.draw` draws each texture that changed, whichever windows show it; one that did not
change costs nothing. Deleting the entity frees the texture: what showed it shows nothing.

**Input** comes from the program, before each `ui.update`:

```cpp
const plum::UiInput input = plum::uiInput(*window, seconds);
ui.sendInput(screen, ui.pointerOn(shown, input.pointer));
ui.update(root, input, renderer);
```

- `ui.sendInput(texture, pointer, events)` takes positions in the texture's logical pixels.
  In a frame without a call its pointer is outside and no button is down.
- `ui.pointerOn(shown, pointer)` turns the window's pointer into the texture's, however
  `shown` is turned, scaled or cut by `uv`. As between windows, a press belongs to where it
  began: one dragged onto the texture does nothing there, one that began on it is followed
  outside. What covers `shown` takes the pointer. `shown` needs `Interactive`;
  with `TakesWheel` the wheel scrolls the texture only and not what is around it.
- `pointOnTexture(shown, point)` is the position alone. For a texture on a mesh see
  `ui.pointerOnMesh` in [Embedding in a game](#embedding-in-a-game).
- `events` are its keys and text. Pass the window's on while they are meant for the texture,
  for example while `shown` (with `Focusable`) has the window's focus:
  `ui.focus().focused() == shown`. `ui.focus(screen)` is the texture's own `FocusManager`.
- `ui.textureSurface(screen)` is the renderer's surface and image, for drawing it yourself.
- Not yet: input methods and screen readers for what is in a texture.

### Accessibility

`ecs/accessibility.hpp`, `accessibility/accessibility.hpp`. Screen readers (VoiceOver,
Narrator, Orca) read and operate the UI through an accessibility tree. With
`ui.setAccessibility(access)` (see [Setting up an application](#setting-up-an-application)),
`UiSystem` builds it while a screen reader is connected (`IAccessibility::active()`;
before that nothing is built, so games pay nothing) and sends only what changed each frame.
The platform side is AccessKit on the desktop: the system's own interface on macOS, UI Automation
on Windows, AT-SPI (over D-Bus) on Linux, where a program without a session bus runs as usual. It
is built by `nix/accesskit-c.nix` (for the cross builds `nix/accesskit-c-cross.nix`) and found by
CMake (`PLUM_ACCESSKIT`, on by default); without it `getAccessibilityComponent()` binds an implementation that is
never active.

**In the browser** the component keeps a hidden copy of the tree in the page
(`accessibility/src/accessibility_web.js`): one transparent element per node with its ARIA
role, name and state (`role="checkbox"`, `aria-checked`, `aria-valuenow`...), placed over
the canvas where the node is drawn, so screen readers (and touch exploration) find it there.
The elements take no pointer events (the mouse reaches the canvas), are not in the browser's
Tab order (the engine keeps its own), and keys reach the engine as before. Engine focus moves
browser focus to the node's element; a screen reader moving focus or pressing an element
becomes a Focus or Click request. Browsers do not tell a page whether a screen reader runs,
so the copy is **always kept** (only changed nodes are written: about 0.2 ms per drawn frame
for the sandbox's 128 nodes, measured natively); an app that wants none does not install
`getAccessibilityComponent()` / call `setAccessibility`. Text fields are read (role textbox
with their text); typing still goes through the engine, not the element.

**What the engine describes by itself:** each widget from its component (`Checkbox` a check
box named by its label and checked or not, `ToggleSwitch` a switch, `RadioGroup` a radio
group with a radio button per option, `Slider` and `NumberField` a slider and a spin button
with value, range and step, `ProgressBar` a progress indicator, `Dropdown` a combo box with
its shown choice and whether it is open, its open list a list box of options under it,
`ContextMenu` popups menus under their owner with (checked) menu items, `Tabs` a tab list of
tabs and a tab panel per page, `TreeView` a tree of tree items with their level, their place
among their siblings ("3 of 12", items scrolled out of view counted too), whether
they are selected and (items with children) expanded, and the keys that move the items of a
`draggable` one, `ListView` a list of list items or,
with a selection, a list box of options that say whether they are selected, each with its
place among all items, `TableView` a table (with a selection: a grid) with its numbers of rows
and columns, whose column headers say how they are sorted, and whose rows and cells tell their
place, the dividers of a `SplitPane`
splitters with their position in percent, `TextField` a text, multi-line or password input with its text
(not for passwords) and placeholder, `ColorPicker` a color well with its hex value, in it a slider
for the saturation (its text says the brightness too), the hue and the opacity, and the hex entry), a
`makeButton` button by its label, a `Modal` a modal dialog, a `makeWindow` window (a
`StackingContext`) a group named by its title, a scroll container a scroll view, plain text a
label, and anything else `Interactive` and `Focusable` a button named by its first text. A
widget's parts (a checkbox's mark, a button's label, a number field's buttons) are not nodes
of their own; `Hidden` subtrees, the focus ring, scrollbars and tooltip popups are left out;
an entity's `Tooltip` text becomes its description. Entities without a role pass their
children up to the nearest node. Bounds come from the world transform and the `LayoutRect`
(or `BoxVisual`); the focused node is the focused entity or its nearest described ancestor.

**What a screen reader can do:** Click (as a keyboard activation: a bubbling `Click`),
Focus (`requestFocus`), Increment/Decrement and SetValue on sliders and number fields
(clamped and snapped, emitting `ValueChanged`) and on splitters (emitting `SplitResized`), SetValue on text fields (emitting
`TextChanged`), ShowContextMenu (a `ContextRequested` at the entity's bottom-left), Expand and
Collapse on tree items with children (`TreeToggled`), and on the items of a `draggable` tree
"Move up", "Move down", "Move out of the item around it" and "Move into the item before it"
(`AccessNode::customActions`; `TreeMoveRequested`, as Alt+arrows). What
scrolls (a scroll view, a list, a table) tells how far it is scrolled and how far it goes
(`AccessNode::scroll`), and is scrolled by pages or steps (`ScrollUp`, `ScrollDown`, `ScrollLeft`,
`ScrollRight`, offered while it can go that way) and to a place (`SetScrollOffset`); everything in
a scroll container can be brought into view (`ScrollIntoView`). That is also the way past the last
row of a list, table or tree that makes rows only for what is in view: asking for the last one
there is makes the next ones, and the row that was asked for stays the same node. The
requests are applied with the frame's input; those for entities behind a modal are ignored.

**Text that is read out when it changes** (a live region): give the status line or error
message `Accessible{.live = AccessLive::Polite}`; its text, or that of the entities in it, is
spoken after what the screen reader is saying, wherever the focus is. `Assertive` interrupts:
only for what cannot wait. The engine makes nothing live by itself, progress bars included.

```cpp
plum::spawn(panel, plum::TextVisual{.text = "Ready"},
            plum::Accessible{.live = plum::AccessLive::Polite});  // later: set the text
```

**Roles for lists and tables** (`List`, `ListItem`, `Table`, `Grid`, `Row`, `Cell`, `GridCell`,
`ColumnHeader`) can be given with `Accessible::role` too. `AccessNode` has the fields that
belong to them, for widgets to fill in: `setPosition` and `setSize`, `rowCount`, `columnCount`,
`rowIndex`, `columnIndex` (all counted from 1) and `sort`.

While a screen reader is connected (in the browser: always), a virtualized `TreeView` makes a
new row entity for each item scrolled into view instead of using those that left it: readers
know a node by its entity.

Not every system passes all of these on. AccessKit's adapter for macOS offers VoiceOver neither
Expand and Collapse nor actions of a program's own, and web pages cannot offer them: there the
keys do it (Right and Left, Alt+arrows), which work while the reader is on the item. The page
tells them (`aria-expanded`, `aria-keyshortcuts` from `AccessNode::keyShortcuts`) and keeps
those keys from the browser, where Alt+Left would go back a page.

Of the scrolling, AccessKit's adapters pass on only the bringing into view (VoiceOver does it as
its cursor moves); they tell neither the pages, steps and places nor how far something is scrolled.
On Windows and Linux a reader can also bring a line of a multi-line text field into view
(`AccessActionRequest::run`): the field scrolls its text, the caret stays. A web page is not told of any of it: a browser scrolls a page's own elements for a
screen reader, not what is drawn in a canvas. There the reader's cursor ends at the last row there
is, and the list's keys go on (arrows, PageDown, End).

**Text fields are read by characters, words and lines** on the desktop. Beside its text as a
whole, a field's node has it in runs (`AccessNode::text`: a visual line, or a part of one in one
writing direction) with each character's length, place and width, the starts of words (those of
Ctrl+arrows), and the caret and selection (`AccessNode::textSelection`), which a reader can set
(`AccessAction::SetTextSelection`) and write over (`ReplaceSelectedText`, with the field's rules for
what it accepts, emitting `TextChanged`). A character is what readers see as one: an accented letter, an
emoji of several code points. A password field tells its bullets only, neither the text nor where
its words start. While an input method composes, what it shows is part of the text and the selection
stays the input method's. The runs are made only while a reader is connected, and again only for
fields whose text, width or font changed. An adapter that cannot use them says so
(`IAccessibility::takesText`): the browser's copy has the text as a whole only.

Not yet: reading by character in a browser.

#### `Accessible`

**data** · `ecs/accessibility.hpp`

For what the engine cannot tell by itself (an image, a custom control) or to rename a
widget (a "×" button that should be read as "Close").

| Field | Type | Default | Meaning |
|---|---|---|---|
| `role` | `AccessRole` | `Unknown` | Unknown: keep the role the engine finds. Set on an entity without one (a `BoxVisual` picture: `AccessRole::Image`), it makes it a node. `accessRoleName(role)` gives its name as text. |
| `name` | `std::string` | `""` | Empty: the name the engine finds. |
| `description` | `std::string` | `""` | Empty: the entity's `Tooltip` text, if any. |
| `hidden` | `bool` | `false` | Leaves the entity and its subtree out (decoration). |
| `live` | `AccessLive` | `Off` | `Polite` or `Assertive`: its text is read out when it changes. An entity without a role becomes a group. Set it with the first text, before the change that is to be heard. |
| `value` | `std::string` | `""` | The value as text, where a number does not say it ("Medium"). |
| `checked` | `optional<bool>` | unset | With the roles `CheckBox`, `Switch`, `RadioButton`. |
| `number`, `minimum`, `maximum`, `step` | `optional<double>` | unset | With the roles `Slider`, `SpinButton`, `ProgressIndicator`. |

The last ones are for a control of your own; `bindWith<Accessible>` keeps them current. If the control
is [`Adjustable`](#tags) too and has a `number`, readers offer to change it: the control gets
`AdjustRequested{steps, value}`, and its handler sets the value as if the user had
(`widget-template/src/rating.cpp` is an example).

`buildAccessTree(root, contentScale, focused)` returns the tree as it would be sent and
`describeAccessNode(node)` one line per node (`CheckBox "Sound" checked`), for debug views
and tests; the sandbox's Gallery has a "Screen reader" page that shows the focused node, a text
field's caret as readers are told it, and a list that scrolls as a reader asks.

### Widgets

`ecs/widgets.hpp`. Sample widgets built from the components above.
`registerWidgetComponents(world)` once, `updateWidgets(world, renderer)` every frame after
layout (`UiSystem` does both): it sets new widgets up (their parts, components and observers), places their parts
and lays out dropdown popups.

A widget may be deleted at any time, also while its list or menu is open: that closes in the
next update. Removing only its component (`entity.remove<Dropdown>()`) closes it too and ends
what it does; its parts stay, without effect, and work again when the component is added back.
Deleting single parts of a widget is not useful but does no harm; checkboxes, switches, radio
groups, color pickers and tables make lost parts anew.

#### Building blocks: `makeWindow`, `makeLabel`, `makeButton`

Functions that create configured entities and return them, to set more on:

- `makeLabel(parent, text, size = 0, role = ThemeColor::Text)`: a `TextVisual` child in a
  theme text color; size 0 is the theme's `textSize`.
- `makeButton(parent, text, ButtonStyle)`: a row container around a label, themed box
  colors that follow hover and press, rounded corners, `Interactive` and `Focusable`; it
  emits `Click` like any interactive entity. Without text it has no label (give it a fixed
  `LayoutItem` and zero padding for an icon button). The button gets `Button{label}`.
- `makeWindow(parent, WindowStyle)`: a column container with the theme's `Window` color and
  radius and its own `StackingContext`; optionally a title, a border, dragging. It is a
  layout root, laid out by `UiSystem::update` like every other.

| `ButtonStyle` field | Type | Default | Meaning |
|---|---|---|---|
| `role` | `ThemeColor` | `Raised` | Box color; `Accent` and `Danger` get `TextOnAccent` text, others `Text`. |
| `textSize` | `float` | `0` | Label size; 0: the theme's `textSize`. |
| `padding` | `vec4` | `{14, 6, 14, 6}` | Around the label: left, top, right, bottom. |
| `radius` | `ThemeRadius` | `Control` | Corner role. |
| `justify` | `LayoutJustify` | `Center` | Where the label is in a button wider than it (stretched, or in a grid): `Start` for buttons that are the rows of a list. |

| `WindowStyle` field | Type | Default | Meaning |
|---|---|---|---|
| `position` | `vec2` | `{0, 0}` | Top-left corner in the parent's space. |
| `width` | `SizeRule` | `fit()` | The window's width rule (its height fits the content). |
| `padding` | `vec4` | `{10, 8, 10, 10}` | Left, top, right, bottom. |
| `gap` | `float` | `6` | Between children. |
| `align` | `LayoutAlign` | `Stretch` | Children across the window's width. |
| `layer` | `uint8_t` | `0` | The window's layer; its contents draw on it. |
| `title` | `std::string` | empty | A small dim label as the first child (theme `smallTextSize`, `TextDim`). |
| `draggable` | `bool` | `true` | Drag it by its title and padding (controls inside keep their presses). |
| `border` | `bool` | `false` | A 1 px outline in the theme's `Border` color. |
| `shadow` | `bool` | `true` | A `ShadowVisual` under the window. |

<!-- guide-example: buttons -->
```cpp
const flecs::entity window = plum::makeWindow(root, {.title = "Buttons"});
const flecs::entity row = plum::spawn(window, plum::rowLayout());
plum::makeButton(row, "Cancel");
plum::makeButton(row, "Save", {.role = plum::ThemeColor::Accent});
plum::makeButton(row, "Delete", {.role = plum::ThemeColor::Danger});
// An icon-sized round button: no text, no padding, a fixed size.
plum::makeButton(row, "", {.role = plum::ThemeColor::Danger, .padding = glm::vec4{0},
                             .radius = plum::ThemeRadius::Round})
    .set<plum::LayoutItem>({plum::SizeRule::fixed(22), plum::SizeRule::fixed(22)});
```

<img src="images/buttons.png" width="344" alt="Buttons in a window">
<!-- /guide-example -->

#### `Slider`

**data** · `ecs/widgets.hpp`

A horizontal slider. The entity is the track: give it a `LayoutItem` (e.g. grow × fixed 6);
it gets a `BoxVisual` if it has none, and a knob child (tag `SliderKnob`). Drag the knob or
click the track. It takes the focus, by Tab too, and these keys:

| Key | Does |
|---|---|
| Arrow keys along the slider | One `step`; without one, a fiftieth of the range. The knob goes where the arrow points. |
| PageUp, PageDown | Up or down by a tenth of the range, in whole steps, at least two. |
| Home, End | To `min` and `max`. |

A gamepad's D-pad and stick are the arrow keys. The axis is the slider's as it is drawn: one
turned upright (`Transform2D::rotation`) goes by Up and Down. The other two arrows are not its
own: they scroll the container around it, or move the focus (`FocusNavigation`). The keys it uses scroll
nothing, and Enter and Space do nothing to it. Emits `ValueChanged{value}` on each change by the
user, whichever way it was made.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `value` | `float` | `0.5` | Current value, kept within `min`..`max`. Set it to move the knob from code. |
| `min` | `float` | `0` | Value at the left end. |
| `max` | `float` | `1` | Value at the right end. |
| `step` | `float` | `0` | Values snap to multiples of it; `0`: continuous. |
| `knobSize` | `float` | `14` | Knob width and height. |
| `trackColor` | `optional<vec4>` | unset | Unset: theme `Field`. |
| `knobColor` | `optional<vec4>` | unset | Unset: theme `Accent`. |

#### `ResizeHandle`

**data** · `ecs/widgets.hpp`

A grip at the bottom-right corner of `target` (as its child) that resizes it by dragging:
it sets the target's `LayoutItem` to fixed sizes along the enabled axes. Gets a
`BoxVisual` if it has none; adds `Draggable`.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `target` | `flecs::entity` | invalid (the handle's parent) | What gets resized. |
| `horizontal` | `bool` | `true` | Resizes the width. |
| `vertical` | `bool` | `false` | Resizes the height. |
| `min` | `vec2` | `{0, 0}` | Smallest size; never below the target's `LayoutRect::contentMin` either. |
| `max` | `vec2` | infinity | Largest size. |
| `size` | `float` | `12` | Side of the square grip. |

#### `SplitPane`

**data** · `ecs/widgets.hpp`

Lays out its children (the *panes*) side by side, or stacked when `vertical`, filling the
split, with a divider between each two. Dragging a divider (or focusing it with Tab and
pressing the arrow keys along the axis, 16 px a press, PageUp or PageDown, 80 px, Home or End)
shares the room between its two panes differently; the others keep their sizes. A double click on a divider gives every
pane its original share back: the `ratios` the application set last, also when saved ones
replaced them. The panes' sizes along the axis, without
the dividers, stay in the proportions of `ratios` as the split is resized.

```cpp
const flecs::entity split = plum::spawn(window, plum::SplitPane{.ratios = {1, 3}},
                                        plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::grow()},
                                        plum::Persist{"editor/split"});  // the shares come back
plum::spawn(split, plum::surface(plum::ThemeColor::Surface));  // a quarter
plum::spawn(split, plum::surface(plum::ThemeColor::Field));    // three quarters
```

| Field | Type | Default | Meaning |
|---|---|---|---|
| `vertical` | `bool` | `false` | Panes stacked (a column) instead of side by side. |
| `ratios` | `vector<float>` | empty | Each pane's share, in scene order; missing or non-positive entries count 1. Written by the widget when a divider moves. |
| `minPane` | `float` | `48` | A divider is never moved so that a pane gets smaller than this along the axis. A pane may get smaller than its content needs: what does not fit is cut off at the pane's edge (drawing and clicks). Choose a larger `minPane` when that must not happen. |
| `divider` | `float` | `6` | The dividers' thickness: the area that can be grabbed. A 1 px line in the theme's `Border` color shows in its middle, lighter while hovered or dragged. |

The widget writes the split's `LayoutContainer` and each pane's `LayoutItem` along the
axis (a percent rule from its share, the minimum `minPane`, shrink 1); the rule across
the axis is the pane's own (it stretches). Hidden panes take no room and get no divider,
and keep their share for when they show again; `Floating` children are not panes. The
dividers are `WidgetPart` children carrying `SplitDivider{before, after}` (the panes
around them, by index among all panes). After a move the split gets
`SplitResized{before}`. With `Persist` the ratios are kept (`key/ratios`). For screen
readers a divider is a splitter: its value is the share of the pane before it in percent of
the two panes around it.

#### `DockSpace`

**data** · `ecs/widgets.hpp`

A dock layout like an IDE's: panels as tabs in *stacks* (detachable `Tabs` of the dock's
`group`), the stacks in `SplitPane`s. The application builds the tree, one child of the
dock space: a stack, or a split of stacks and further splits. The user rearranges it:

- A tab dragged off its bar and released over a stack (not over a bar) is asked to be
  docked there: near an edge of the stack (its outer quarter) into a new stack beside it,
  which takes half of the stack's room, elsewhere into the stack. While the tab is dragged,
  the area it would take is shown in the accent color over the stack.
- Released on a bar it moves into that bar (`TabMoveRequested`); away from every stack
  it gets a window of its own (`TabDetachRequested`), which can be dragged back. That window
  holds a `DockSpace` of the same group: other tabs can be docked beside the first one there
  too, and the window closes when the last tab has left it.
- Where windows overlap, the one in front takes the drop.
- Stacks emptied by moves are removed; a split left with one pane gives its place to it.
  The last stack stays.

As with `Tabs`, nothing moves by itself: the requests of all its stacks (also of stacks
made by docking, and of windows torn off them) arrive at the `DockSpace`, and the
application agrees by calling the functions.

```cpp
const flecs::entity dock = plum::spawn(window, plum::DockSpace{.group = "editor"},
                                       plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::grow()});
const flecs::entity split = plum::spawn(dock, plum::SplitPane{.ratios = {1, 3}});
const flecs::entity tools = plum::spawn(split, plum::Tabs{.labels = {"Files", "Search"}, .detachable = true, .group = "editor"});
// ... one page per label as children of `tools`, and a second stack in `split`
dock.observe<plum::TabDockRequested>([](plum::TabDockRequested& r) { plum::dockTab(r.tabs, r.index, r.stack, r.side); });
dock.observe<plum::TabMoveRequested>([](plum::TabMoveRequested& r) { plum::moveTab(r.tabs, r.index, r.to, r.at); });
dock.observe<plum::TabDetachRequested>([](plum::TabDetachRequested& r) { plum::detachTab(r.tabs, r.index, r.screenPosition); });
```

| Field | Type | Default | Meaning |
|---|---|---|---|
| `group` | `string` | `"dock"` | Its stacks' `Tabs::group`: tabs dock only within one group. |
| `rememberClosed` | `bool` | `false` | Tabs closed in any of its stacks (or in windows torn off them) stay closed after a restart, see [closed tabs](#closed-tabs). |

With `Persist` the layout comes back after a restart (see [Settings kept between
runs](#settings-kept-between-runs)); give the tabs `keys` when labels may change.

`dockTab(tabs, index, stack, side)` docks tab `index` of `tabs` at `side` of `stack`
(`DockSide::Center`, `Left`, `Right`, `Top`, `Bottom`): Center moves it into the stack as
its last tab; a side makes a stack with `stack`'s options beside it, in `stack`'s split
when that runs along the same axis (the two share `stack`'s share), else in a new split
in `stack`'s place. Called inside an event handler, the work waits until the frame's
events are delivered. The dock space writes its `LayoutContainer` and makes the tree's
root grow; the preview is a `DockPreview` widget part.

#### `ContextMenu`

**data** · `ecs/widgets.hpp`

A menu that opens where the user asks for one on the entity or anything inside it: a
right click (on a Mac also Ctrl+click), or Shift+F10 / the Menu key while it has focus (the `ContextRequested` event,
which bubbles). While open it has the keyboard: Up/Down move the highlight past disabled
items and separators, Home/End jump, Enter or Space choose, Escape closes. That begins at once: keys
of the same frame, after the one that opened it, are the menu's already. The pointer
highlights the row it is over. A click on an item chooses it, a click anywhere else closes
the menu. Choosing emits `MenuChosen{index, path, id, role, handled}` on the entity; after a choice or
Escape, focus returns to where it was. `openContextMenu(entity, at)` opens it from code.

Items with a `submenu` show an arrow and open their items beside the menu (to the right,
or to the left without room) when hovered, clicked, or highlighted and Right, Enter or
Space pressed; Left or Escape close the innermost submenu, and hovering a plain item
closes the submenus beside it. Hovering highlights a row at once, but submenus open and
close only after the pointer rested on a row for `submenuDelay` (like native menus); while
the pointer moves towards an open submenu (inside the triangle from where it was to the
submenu's near edge), the rows it crosses on the way change nothing, so a diagonal path
into the submenu keeps it open. Clicks and keys act at once. The top menu keeps the keyboard throughout; keys act on the
innermost open menu. `MenuChosen::index` is the item's index in its own menu, `path` the
indices from the top menu down to it. A `separator` item is a thin line. Near the window's right
edge the menu is moved left, near the bottom it opens upwards.

<!-- guide-example: context-menu -->
```cpp
const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(220), .title = "Files"});
const flecs::entity row = plum::makeButton(window, "report.pdf",
                                           {.role = plum::ThemeColor::Surface, .justify = plum::LayoutJustify::Start});
row.set<plum::ContextMenu>(
       {.items = {{.label = "Open"},
                  {.label = "Open with", .submenu = {{.label = "Viewer"}, {.label = "Editor"}, {.label = "Browser"}}},
                  {.separator = true},
                  {.label = "Rename", .enabled = false},
                  {.label = "Delete"}}})
    .observe<plum::MenuChosen>([](flecs::entity self, plum::MenuChosen& chosen) {
      // chosen.path: {0} Open, {1, 0..2} Open with > ..., {4} Delete
      if (chosen.path == std::vector<int>{4}) {
        self.add<plum::Hidden>();
      }
    });
```

<img src="images/context-menu.png" width="422" alt="A context menu with a separator and an open submenu">
<!-- /guide-example -->

Handlers that open a window or delete the row's ancestors queue that work with
`afterEvents` (see [Pitfalls](#pitfalls)).

| Field | Type | Default | Meaning |
|---|---|---|---|
| `items` | `std::vector<MenuItem>` | `{}` | `MenuItem{label, enabled, checked, separator, submenu, shortcut, id, role}` (`platform/menu.hpp`; the last three: see [`MenuBar`](#menubar), here a shortcut is only shown); disabled items are dim and cannot be chosen; a `checked` item shows a check mark (it follows the field while the menu is open, e.g. through `bindWith<ContextMenu>`); a `separator` is a line (its other fields are not used); a non-empty `submenu` makes the item open those items instead of being chosen. No items: no menu. |
| `textSize` | `float` | `0` | Text size; `0` = the theme's `textSize`. |
| `submenuDelay` | `float` | `0.25` | Seconds the pointer rests on a row before submenus open or close (animation clock; `0`: at once). |

**State** (`ContextMenuState`): `open`, `at`, `highlighted`, `popup`, `submenus` (the open submenus from the top
menu inward, `OpenSubmenu{item, highlighted, popup}`) and what following the pointer needs. Popups carry
`ContextMenuPopup{owner, level}` (0: the top menu), their rows `ContextMenuItem{index, level}`, separators
also `MenuSeparator`. Other `items` while the menu is open show at once; without any it closes.

#### `MenuBar`

**data** · `ecs/widgets.hpp`, items and shortcuts in `platform/menu.hpp`

The program's menus, described once. With a system menu bar (macOS, after
`ui.setSystemMenu(...)`) they are in it and the entity is `Hidden`; everywhere else, and with
`inWindow`, the entity is a row of titles as wide as its container. `MenuChosen` arrives on the
entity in both cases. Change `menus` at any time (labels, `enabled`, `checked`, whole menus),
followed by `modified<MenuBar>()`; `findMenuItem(menus, id)` finds an item. See the recipe [A menu bar](#a-menu-bar).

**Menus that do not fit.** When the bar is narrower than its titles, the last ones are left out, and a
title "»" at the end ("More" for screen readers) has their menus as submenus. `MenuChosen` says the
same `path` and `id` as from the menu itself, and the shortcuts work as before. A bar whose
`LayoutContainer` you made a column or let `wrap` shows all titles.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `menus` | `std::vector<MenuItem>` | `{}` | The menus in the bar, each with its items in `submenu`. A disabled or empty menu does not open. |
| `textSize` | `float` | `0` | Text size in the window; `0` = the theme's `textSize`. |
| `inWindow` | `bool` | `false` | In the window also where the system has a menu bar (games, tests). |

**State** (`MenuBarState`): `titles` (one per menu; they carry `MenuBarTitle{bar, index}`), `shown` (how many of them fit),
`more` (the title "»", invalid until one was needed), `restoreFocus`,
`lastHovered`, `inSystemMenu` (it is `Hidden` because the system's menu bar shows it).

A click on a title opens its menu, a second one closes it. While one is open, hovering another
title moves on, as do Left and Right (Right opens a submenu first). F10, or on Windows, Linux and
the web a tap of the left Alt key (Mac style: Ctrl+F2), goes to the titles with the keyboard: Left,
Right, Home, End move, Down, Up, Enter or Space open, Escape goes back to what had the focus. Within a
menu everything is as in a [`ContextMenu`](#contextmenu).

**Shortcuts.** `Shortcut{key, primary, shift, alt}`: `{.key = Key::S}` is Cmd+S on a Mac and
Ctrl+S elsewhere; `{.key = Key::F5, .primary = false}` is F5 alone. They are shown beside the item
(`shortcutText(shortcut, style)` gives the text) and choose it wherever the focus is in the window.
What has the focus comes first: a key a text field or a `KeyInput` observer used chooses nothing, except
on a Mac, where the system takes keys with Cmd, and F1 to F12, before the window sees them. Disabled
items, items in a disabled menu, and bars that are hidden or behind a modal window do not react.
A shortcut is the key that types the character, wherever the keyboard layout has it (see
[keys and keyboard layouts](#keys-and-keyboard-layouts)).

**Roles** (`MenuItem::role`) bring an item's usual shortcut, its place on a Mac and what it does:

| `MenuRole` | Usual shortcut (Mac) | On a Mac | Does |
|---|---|---|---|
| `About` | | in the application menu | `MenuChosen` |
| `Settings` | Ctrl+, (Cmd+,) | in the application menu | `MenuChosen` |
| `Quit` | Ctrl+Q (Cmd+Q) | in the application menu | `MenuChosen`; unless `handled`, `IWindow::requestClose()` on the main window, so a program that asks about unsaved work asks here too |
| `Undo`, `Redo`, `Cut`, `Copy`, `Paste`, `SelectAll` | Ctrl+Z, Y, X, C, V, A (Redo: Shift+Cmd+Z) | where they are listed | the key, for what has the focus: a text field edits. `MenuChosen` only if nothing used it |
| `Window` (a menu) | | its items are at the top of the system's Window menu | |
| `Help` (a menu) | | last, with the system's search field | |

`editMenu()` is the usual Edit menu. To do your own Undo when no text field has the focus, handle
`MenuChosen` with `role == MenuRole::Undo`, or observe `KeyInput`; to replace an edit command
altogether give the item no role and an `id`. The Mac's application menu (About, Services, Hide, Quit) and
Window menu are there without any `MenuBar`; without a Quit item, Cmd+Q asks every window to close.

With several windows each may have a `MenuBar`. The system's menu bar shows the first one of
the window with the keyboard; a window without one (a tool window) leaves it as it was. Further bars of
the same window stay in it, and so does one in a [UI in a texture](#ui-in-a-texture). In a browser the shortcuts are kept from the page (Ctrl+S does not save it);
a few belong to the browser and never arrive (Ctrl+N, Ctrl+T, Ctrl+W).

Behind a modal window only edit commands and Quit can be chosen in the system's menu bar. In tests
`tests/fake_system_menu.hpp` stands in for it.

#### `Tooltip`

**data** · `ecs/widgets.hpp`

Text in a small popup below the entity once the pointer has rested on it, or on something
inside it, for `delay` seconds (the innermost `Tooltip` around the hovered entity counts).
It hides when the pointer leaves, on a press and on Escape, and comes back only after the
pointer has left and returned. That Escape does nothing else (focus stays, no key event):
a tooltip can be dismissed without moving the pointer. `tooltipShown(world)` and
`hideTooltip(world)` do the same from code. Hover needs `Interactive` entities, so put it on a button, a row or
an icon. Text longer than 280 px wraps; the time comes from the animation clock.

In a scroll container (or a `ClipsChildren` entity) the popup sits below the part of the entity
that shows, not below what is scrolled away; so a long list or tree can have a tooltip itself.
When nothing of the entity itself shows (it has no size, say, and only something inside it is
hovered), the popup is at the pointer.

```cpp
plum::makeButton(toolbar, "Save").set<plum::Tooltip>({.text = "Saves the file (Ctrl+S)"});
```

| Field | Type | Default | Meaning |
|---|---|---|---|
| `text` | `std::string` | `""` | What it says; changes show while it is open. Empty: no tooltip. |
| `delay` | `float` | `0.6` | Seconds of rest before it appears. |
| `textSize` | `float` | `0` | Text size; `0` = the theme's `smallTextSize`. |
| `followPointer` | `bool` | `false` | At the pointer (20 px below it, or above it near the window's bottom) and following it while it moves over the entity, instead of below the entity. |

The popup carries `TooltipPopup{owner}`.

#### `Dropdown`

**data** · `ecs/widgets.hpp`

A selection from a list. The entity is the closed control (give it a `LayoutItem`): it
shows the chosen option (or `placeholder`) and an arrow, and gets a background, state
colors and focus. A click, or Enter/Space, opens a popup list: a window (`StackingContext`,
in front of everything) attached to the scene's top entity, so no panel or scroll list
clips it; below the control, or above it when there is no room below. Choosing emits
`SelectionChanged{index}`. Escape, clicking or tabbing elsewhere, or hiding the dropdown
closes it. Up/Down move the highlight while open and change the selection while closed;
typing jumps to the first option starting with the typed letters (within a second of each
other). The selected option has a check mark.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `options` | `std::vector<std::string>` | empty | The choices, in order. |
| `selected` | `int` | `-1` | Index into `options`; `-1`: none (shows the placeholder). Set it to choose from code. |
| `disabled` | `std::vector<int>` | `{}` | Options shown dim that cannot be chosen; the keyboard and type-to-search skip them. |
| `groups` | `std::vector<DropdownGroup>` | `{}` | `DropdownGroup{label, first}`: a small caption above option `first`. |
| `multiple` | `bool` | `false` | Multi-select: a click or Enter/Space toggles an option in `chosen` (each emits `SelectionChanged` with it) and the list stays open; the control shows the chosen option or "N selected". Arrows and typing do not change a closed multi-select. |
| `chosen` | `std::vector<int>` | `{}` | `multiple`: the chosen options, ascending. Set it from code to choose. |
| `placeholder` | `std::string` | `"Select"` | Shown while nothing is selected. |
| `textSize` | `float` | `0` | Pixels per em; `0` = the theme's `textSize`. |
| `maxVisible` | `int` | `6` | Rows the popup shows before it scrolls (by the wheel, and to a newly highlighted option: on opening, by the arrow keys or typing). |
| `color` | `optional<vec4>` | unset | Closed control; unset: theme `Raised`. |
| `popupColor` | `optional<vec4>` | unset | Popup background; unset: theme `Surface`. |
| `textColor` | `optional<vec4>` | unset | Unset: theme `Text`. |
| `highlightColor` | `optional<vec4>` | unset | Highlighted row; unset: theme `Accent`. |

**State** (`DropdownState`): `open` (set it, followed by `modified<DropdownState>()`, to open or close
the list from code), `highlighted`, `popup`, `label`, `search`, `lastTyped`. The popup window carries `DropdownPopup{owner}` (the dropdown) and each row `DropdownOption{index}`.

<!-- guide-example: slider-dropdown -->
```cpp
const flecs::entity window =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .gap = 10, .title = "Audio"});
plum::spawn(window,
            plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(6)},
            plum::Slider{.value = 70, .min = 0, .max = 100});
plum::spawn(window, plum::Dropdown{.options = {"Speakers", "Headphones", "HDMI"}, .selected = 1},
            plum::DropdownState{.open = true});
```

<img src="images/slider-dropdown.png" width="324" alt="A slider and an open dropdown">
<!-- /guide-example -->

#### `ColorPicker`

**data** · `ecs/widgets.hpp`

A saturation/value field, a hue bar, an optional alpha bar (both with the theme's control
corners), a swatch and a hex field (`#RRGGBB` / `#RRGGBBAA`). Drag in the field and bars, or type a hex value (Enter or a
valid entry applies it). The field and the bars are Tab stops of their own: the arrow keys go
by a fiftieth, PageUp and PageDown by a tenth (in the field up and down), Home and End to the
ends (in the field left and right), as on a [`Slider`](#slider). Emits `ColorChanged{color}` on each change by the user. Keeps its
hue through grey and black. The entity gets a column layout holding the parts; give it a
`LayoutItem` (fit is fine). The parts are created after layout and laid out from the next
frame.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `color` | color | `{0.36, 0.42, 0.95, 1}` | The chosen color. Set it to change the picker from code. |
| `alpha` | `bool` | `true` | Shows the alpha bar and uses `#RRGGBBAA`. |
| `size` | `float` | `160` | Width of the field and bars, height of the field. |

**State** (`ColorPickerState`): `hsv`, `shown` and the part entities (`entry` is the row of `swatch` and `hex`). Helpers: `hsvToRgb`, `rgbToHsv`,
`colorToHex`, `colorFromHex`.

<!-- guide-example: color-picker -->
```cpp
const flecs::entity window = plum::makeWindow(root, {.title = "Accent color"});
plum::spawn(window, plum::ColorPicker{.color = {0.36F, 0.42F, 0.95F, 1.0F}})
    .observe<plum::ColorChanged>([](flecs::entity self, plum::ColorChanged& changed) {
      plum::Theme theme = plum::themeOf(self.world());  // the picked color becomes the accent
      theme.set(plum::ThemeColor::Accent, changed.color);
      self.world().set<plum::Theme>(theme);
    });
```

<img src="images/color-picker.png" width="244" alt="The color picker">
<!-- /guide-example -->

#### `Checkbox`

**data** · `ecs/widgets.hpp`

A checkbox with a label. The entity is the control: a row with a box (theme `Field` with a
`Border` outline; `Accent` with a white check mark when checked), then the label. It is
`Interactive` and `Focusable`: a click, Enter or Space toggles it and emits
`Toggled{on}`. Its parts follow the component every frame, so setting `checked` or `label`
from code shows (without an event).

| Field | Type | Default | Meaning |
|---|---|---|---|
| `checked` | `bool` | `false` | The state. Set it to change it from code. |
| `label` | `std::string` | empty | The text after the box. |
| `textSize` | `float` | `0` | Text size, pixels per em; the box is 1.1 em. 0: the theme's `textSize`. |

#### `ToggleSwitch`

**data** · `ecs/widgets.hpp`

An on/off switch with a label: a pill-shaped track (theme `Border` off, `Accent` on) with a
round knob that sits left (off) or right (on), then the label. Works like `Checkbox`:
`Toggled{on}`, keyboard activation, state from code. When the state changes, the knob
slides to its side in 0.15 s (eased, on the animation clock, asking for frames while it
moves); without an animation clock, while hidden and when it first appears it jumps.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `on` | `bool` | `false` | The state. Set it to change it from code. |
| `label` | `std::string` | empty | The text after the switch. |
| `textSize` | `float` | `0` | Text size, pixels per em; the track is 1.3 em high. 0: the theme's `textSize`. |

#### `RadioGroup`

**data** · `ecs/widgets.hpp`

One choice out of several: a row per option (a round mark, `Accent` dot when chosen, then
its text), laid out along `direction` unless the entity has its own `LayoutContainer`. Each
row is `Interactive` and `Focusable` with `RadioOption{index}`; a click, Enter or Space
chooses, and the group emits `SelectionChanged{index}`. The group is one Tab stop (the
chosen row, or the first while none is; the others are `OutOfTabOrder`); on a focused row
Up/Left and Down/Right choose the previous or next option, wrapping, and focus moves along.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `options` | `std::vector<std::string>` | empty | The choices; changing them rebuilds the rows. |
| `selected` | `int` | `-1` | Index into `options`; -1: none. Set it to change it from code. |
| `direction` | `LayoutDirection` | `Column` | `Column` (one below the other) or `Row`. |
| `textSize` | `float` | `0` | Text size, pixels per em. 0: the theme's `textSize`. |

<!-- guide-example: choices -->
```cpp
const flecs::entity window = plum::makeWindow(root, {.gap = 10, .title = "Settings"});
plum::spawn(window, plum::Checkbox{.checked = true, .label = "Sound"});
plum::spawn(window, plum::Checkbox{.label = "Music"});
plum::spawn(window, plum::ToggleSwitch{.on = true, .label = "Vsync"});
plum::spawn(window, plum::ToggleSwitch{.label = "Fullscreen"});
plum::spawn(
    window,
    plum::RadioGroup{.options = {"Low", "Medium", "High"}, .selected = 1, .direction = plum::LayoutDirection::Row});
```

<img src="images/choices.png" width="311" alt="Checkboxes, toggle switches and a radio group">
<!-- /guide-example -->

#### `Tabs`

**data** · `ecs/widgets.hpp`

Tabs over pages. The entity becomes a column (unless it has a `LayoutContainer`) whose
first child is a bar (`TabBar`) with one tab (`Tab{index}`) per label. Its other children
(with a `Transform2D`, not `Floating`) are the pages, in order; only the selected one is
shown. A page is anything laid out: a label, or a container holding the page's content (a
bare `plum::spawn(tabs)` has no `Transform2D` and is not a page). A click selects a tab; Left/Right/Home/End on a focused tab select and focus
another (counted from the selection, so several presses in one frame each move one tab). Only the selected tab is a Tab stop (the others are `OutOfTabOrder`). Changes
emit `SelectionChanged`. With `vertical`, the entity becomes a row: the bar is a column of
equally wide tabs left of the pages, and Up/Down move along it too (a horizontal bar
leaves Up/Down to an outer scroll container).

| Field | Type | Default | Meaning |
|---|---|---|---|
| `labels` | `std::vector<std::string>` | `{}` | One tab each; changes rebuild the bar. |
| `selected` | `int` | `0` | The shown page; set it to change it from code. |
| `textSize` | `float` | `0` | Text size; `0` = the theme's `textSize`. |
| `vertical` | `bool` | `false` | The bar as a column left of the pages. Chosen when the tabs are set up. |
| `closable` | `bool` | `false` | Each tab gets a close button (×). It, a middle click on the tab, or Delete on a focused tab, emits `TabCloseRequested{index}`; nothing closes by itself: call `closeTab(tabs, index)` to agree. |
| `reorderable` | `bool` | `false` | Tabs can be dragged along the bar, and Ctrl+Shift+Left/Right (in a vertical bar also Up/Down) move the focused tab by one place (a dragged tab stays inside the bar; with `detachable`, where the pointer is released decides a tear-off); after a drop or a key, labels, pages and the selection follow the new order and `TabMoved{from, to}` is emitted. |
| `keys` | `std::vector<std::string>` | `{}` | Stable identities, one per label, that move with their tabs: what saved orders, selections and dock layouts match (labels may repeat or be translated). Empty (or another count): the labels serve. `tabKey(tabs, i)` reads one. |
| `rememberClosed` | `bool` | `false` | With `Persist`: tabs the user closed stay closed after a restart, see [closed tabs](#closed-tabs). |
| `detachable`, `group` | `bool`, `string` | `false`, `""` | Tear-off tabs (implies `reorderable`): a tab released more than 40 px from its bar asks to move onto the detachable bar of the same `group` under the pointer, in any window (`TabMoveRequested{index, to, at, tabs}`), or into a window of its own (`TabDetachRequested{index, screenPosition, tabs}`). A tab dragged that far (or over another of the application's windows) is outlined in the accent color (`TearingOff`); over a bar it would move into, an accent line shows the gap it would land in, and over a `Tabs` whose tabs are all gone (which takes drops anywhere on it) the whole of it is tinted. Nothing moves by itself (see below). |

`closeTab(tabs, index)` removes the label and deletes the page entity. The selection stays
on the same page, or moves to the next one (the previous one at the end) when the selected
tab closes; a focused tab's focus moves to the newly selected tab. It emits nothing.

<a id="closed-tabs"></a>**Closed tabs.** An application builds all its tabs at every start, so
closed ones come back, unless `rememberClosed` is set (on the `Tabs`, or on the `DockSpace`
for its stacks). `closeTab` then notes the tab's key in `ClosedTabs{keys}` on that entity,
also for tabs torn off into windows, and `Persist` keeps the list. Turn it on only with a way
to open closed tabs again:

- Add the label, key and page to a `Tabs`, as for any new tab. Its key leaves the list in the
  same frame. `ClosedTabs::keys` tells what a "Reopen" menu could offer.
- Or build the bar anew under the same `Persist` key, with a `ClosedTabs{}` of its own, which
  counts instead of the saved list (the sandbox's Gallery does this for "Reopen closed pages").

Tabs are told apart by their keys: one that is new in this version is shown, one that is gone
is ignored, and one whose key another open tab has too is not remembered (give tabs with the
same label `keys`).

```cpp
const flecs::entity tabs = plum::spawn(window, plum::Tabs{.labels = names, .closable = true, .rememberClosed = true},
                                       plum::Persist{"editor/tabs"});
if (reopenAll) {
  tabs.set<plum::ClosedTabs>({});
}
```

**Tear-off tabs.** With `detachable`, answer the requests with `detachTab(tabs, index,
screenPosition)` (a native window near the pointer holding a one-tab, detachable `Tabs`
with the page, which keeps its state; it returns the window) and `moveTab(from, index, to,
at)` (label and page into another `Tabs`, selected there). A window made by `detachTab`
closes when its last tab is moved away or closed. A drop is matched in the target bar's
own coordinates, so a turned or scaled bar takes tabs where it is drawn. Its own close button (or the × of its
in-page stand-in) asks to close each of its tabs, last first, with `TabCloseRequested`:
a handler that calls `closeTab` closes them and so the window; one that ignores the
requests keeps it open. The torn-off `Tabs` remembers where it came from
(`TabsOrigin`): its requests (close, detach, move) arrive at the original `Tabs`, with
`tabs` naming the one they are about, so handlers on the original serve all of them; use
`request.tabs` rather than the entity the event arrived on.

```cpp
tabs.observe<plum::TabDetachRequested>([](plum::TabDetachRequested& r) {
  plum::detachTab(r.tabs, r.index, r.screenPosition);
});
tabs.observe<plum::TabMoveRequested>([](plum::TabMoveRequested& r) {
  plum::moveTab(r.tabs, r.index, r.to, r.at);
});
```

<!-- guide-example: tabs-editable -->
```cpp
const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(340), .title = "Editor"});
const flecs::entity tabs = plum::spawn(
    window,
    plum::Tabs{.labels = {"main.cpp", "scene.cpp", "notes.md"}, .closable = true, .reorderable = true});
for (const char* text : {"int main() { ... }", "void submit() { ... }", "# Notes"}) {
  plum::makeLabel(tabs, text, 0.0F, plum::ThemeColor::TextDim);
}
// Nothing closes by itself: the app agrees (or asks to save first).
tabs.observe<plum::TabCloseRequested>([](plum::TabCloseRequested& request) {
  plum::closeTab(request.tabs, request.index);
});
```

<img src="images/tabs-editable.png" width="417" alt="Closable, reorderable tabs">
<!-- /guide-example -->

<!-- guide-example: tabs-vertical -->
```cpp
const flecs::entity window = plum::makeWindow(root, {.title = "Preferences"});
const flecs::entity tabs = plum::spawn(
    window,
    plum::Tabs{.labels = {"General", "Appearance", "Shortcuts"}, .selected = 1, .vertical = true});
plum::makeLabel(tabs, "General settings");
const flecs::entity appearance = plum::spawn(
    tabs,
    plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .gap = 8});
plum::spawn(appearance, plum::ToggleSwitch{.on = true, .label = "Dark theme"});
plum::spawn(appearance, plum::Checkbox{.label = "Reduce motion"});
plum::makeLabel(tabs, "Keyboard shortcuts");
```

<img src="images/tabs-vertical.png" width="338" alt="Vertical tabs">
<!-- /guide-example -->

#### `NumberField`

**data** · `ecs/widgets.hpp`

A number entry: a right-aligned text field between a minus and a plus button (or alone,
with `buttons = false`, where space is short: the Inspector's fields). The field
takes digits (plus a sign and a decimal separator when `decimals` > 0); typed text applies on
Enter or when the field loses focus, and text that is not a number goes back to the value.
Up/Down in the field and the buttons step. Values are clamped to `[min, max]` and snapped to
steps from `min` (or 0). Changes emit `ValueChanged`; the field follows `value` set from
code unless it is being edited.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `value` | `double` | `0` | The number. Whole numbers are exact up to 2^53. |
| `min`, `max` | `double` | -inf, inf | Limits. |
| `step` | `double` | `1` | Step of the buttons and keys, and the grid values snap to (0: no snapping). |
| `decimals` | `int` | `0` | Digits after the separator, shown and kept. |
| `buttons` | `bool` | `true` | The minus and plus buttons; `false`: the text field alone (typing and Up/Down still work). |
| `scrub` | `bool` | `false` | Dragging sideways on the text changes the value: a `step` (1 without one) per 4 px, ten times faster with Shift, ten times slower with Alt; Escape brings the old value back. A click still edits the text, and while it is edited a drag selects text. The Inspector's number fields do this. |
| `width` | `float` | `72` | Width of the text field. |
| `textSize` | `float` | `0` | Text size; `0` = the theme's `textSize`. |

**State** (`NumberFieldState`): `field`, `minus`, `plus`, the parts (no `minus`/`plus` without buttons).

#### `ProgressBar`

**data** · `ecs/widgets.hpp`

A track (theme `Field`, round ends) filled from the left to `value` in the theme's
`Accent`. `indeterminate` sweeps a segment across instead (time from the animation clock).
Without a `LayoutItem` it grows across its container and is `height` high.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `value` | `float` | `0` | Progress, 0 to 1 (clamped). |
| `indeterminate` | `bool` | `false` | Unknown progress: a sweeping segment. |
| `height` | `float` | `6` | Height when it has no `LayoutItem`. |

<!-- guide-example: tabs-number-progress -->
```cpp
const flecs::entity window =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(300), .title = "Export"});
const flecs::entity tabs =
    plum::spawn(window, plum::Tabs{.labels = {"Image", "Video", "Audio"}});
// The pages: the Tabs entity's other children, one shown at a time.
const flecs::entity image = plum::spawn(
    tabs,
    plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .gap = 8, .align = plum::LayoutAlign::Stretch});
plum::makeLabel(tabs, "Video settings");  // page 2
plum::makeLabel(tabs, "Audio settings");  // page 3
const flecs::entity quality = plum::spawn(image, plum::rowLayout(10));
plum::makeLabel(quality, "Quality").set<plum::LayoutItem>({plum::SizeRule::grow()});
plum::spawn(quality, plum::NumberField{.value = 85, .min = 1, .max = 100});
plum::makeLabel(image, "Exporting 3 of 8", 0.0F, plum::ThemeColor::TextDim);
plum::spawn(image, plum::ProgressBar{.value = 0.4F});
```

<img src="images/tabs-number-progress.png" width="364" alt="Tabs, a number field and a progress bar">
<!-- /guide-example -->

#### `TreeView`

**data** · `ecs/widgets.hpp`

A tree of items: one row per visible item (a top-level item, or one whose ancestors are all
expanded), indented by `indent` per depth, with an arrow before items that have children
(› collapsed, ⌄ expanded). The entity becomes a column (unless it has a `LayoutContainer`)
with a `Surface` box behind the rows (unless it has a `BoxVisual`); put it into a
`ScrollContainer` for long trees: the focused row scrolls into view, and so does a
selection set from code (`selected`; through `scrollIntoView`), whose row is made first
if the tree makes rows only for what is in view. Rows are
`TreeRow{key, index}` entities with the menu-row look (`Surface`, the selected one `Accent`).

`items` lists the tree depth first: an item's children follow it with `depth + 1`. An item
with `hasChildren` shows its arrow although nothing follows it yet: add its children when
`TreeToggled` asks for them (lazy loading, e.g. a folder read on demand). Each item's `key`
identifies it: rows, expansion and selection follow the key, not the position, so when
`items` change, rows of items still shown stay the same entities (focus, hover) and only
changed rows are touched. Keys are unique within a tree.

- **Long trees:** inside a vertical `ScrollContainer` (the nearest one around it) the tree
  makes rows only for the items in view and 8 more above and below; the items in between
  are stood in for by spacer entities as high as their rows, so the scroll range, the
  scrollbar and every row's place are as if all rows existed. Rows scrolled out of view are
  reused for the items scrolled in. The selected row and the focused one always exist (focus
  and the Tab stop stay; keys reach every item, and the row focus moves to scrolls into
  view). This needs rows of one height: one line of text each, the same `size`. Outside a
  scroll container every visible item has a row. 10 000 items cost what about 30 rows do.
- **Long names:** let the scroll container scroll sideways too
  (`ScrollContainer{.horizontal = true}`). One that scrolls only vertically is never narrower
  than its widest row and sticks out of a narrower pane, with its scrollbar.
- **Pointer:** a click on a row selects it (and focuses it), a click on its arrow expands
  or collapses it (the press keeps focus in the tree), a double click expands or collapses
  it and emits `TreeActivated`.
- **Keyboard:** the tree is one Tab stop (the selected row, else the first). Up/Down select
  the previous/next row, Home/End the first/last; Right expands a collapsed item or moves
  to its first child; Left collapses an expanded item or moves to its parent; `*` expands the
  item and all its siblings that are collapsed (each emits `TreeToggled`); Enter emits
  `TreeActivated`; typing jumps to the next row whose label starts with the typed letters
  (letters within a second of each other form a prefix). Selection follows focus; several
  keys in one frame each move one row.
- **Several items** (`selection.mode = SelectionMode::Multiple`): the mouse and keys of a
  [`ListView`](#listview), over the rows that are shown (PageUp and PageDown scroll, as in any
  tree). Ctrl+click (Cmd on a Mac) adds or removes an item, Shift+click takes the rows from the
  anchor; Shift with Up, Down, Home, End extends, Ctrl with them goes there without choosing
  (not on a Mac, where Cmd+Up/Down are the ends), Space adds or removes, Ctrl+A takes every
  shown row. `selected` is the current item then, chosen or not, and `selection.keys` what is
  chosen; `TreeSelectionChanged` comes when the latter changes. From code set either: a new
  `selected` chooses that item alone, a change of `selection` moves `selected` to its current
  item (it counts when both changed, so set `selection` in a `TreeSelectionChanged` handler).
  Collapsing an item with chosen ones inside (by the user) chooses the collapsed one in their
  place, so that nothing out of sight is acted on; from code nothing is dropped. Keys of
  items that are gone (removed, or left out by a filter) stay in `keys` and show again when the
  items do; when the current item goes, the next one shown becomes current.
- **Drag and drop** (`draggable`): a row pressed and moved 4 px is dragged; over another
  row (found in the row's own coordinates) its upper quarter means *before* it, its lower
  quarter *after* it, the middle *inside* it (as its last child). A line between the rows
  (from the target's indent) or the target row tinted in the accent color shows it; nothing
  shows over the item itself or its own subtree. The release asks:
  `TreeMoveRequested{key, target, place, keys}` (`TreeDropPlace::Before`, `After`, `Inside`).
  `keys` are all items to move, as they are listed: `key` alone, or, when the dragged item is one of
  several chosen ones, all of them (without those inside another of them, which go along with
  it, and without keys that are no items). A tree without several chosen items can go by `key`.
  Nothing moves by itself: the application moves its data, and `moveTreeItem(tree, key,
  target, place)` moves an item with its subtree in `items` (depths follow),
  `moveTreeItems(tree, keys, target, place)` several, in one go. At the edge of
  the scroll container around the tree the drag scrolls it, faster past the edge; a collapsed
  item opens when the drag rests on the middle of its row for 0.7 seconds (`TreeToggled`, so
  lazy children load). Rows scrolled out of view take no drop. Escape cancels
  the drag: the release then asks for nothing. A drag selects nothing; a press moved less than 4 px stays a click.
- **Moving by keyboard** (`draggable`): Alt+Up and Alt+Down ask to move the current item before
  the one above or after the one below it among its siblings, Alt+Left out of its parent (after
  it), Alt+Right into the sibling before it (as its last child; a collapsed one opens first).
  They send the `TreeMoveRequested` that a drag to that place would send, `keys` included, so the
  same handler does it, and nothing where there is no such place. The moved row keeps the focus
  and is scrolled into view.
- Collapsing the item around the selected one (by the user) selects the collapsed item.
- Changes from code (`items`, `expanded`, `selected`, `setTreeExpanded()`) emit nothing;
  the user's emit `TreeSelectionChanged{key}` and `TreeToggled{key, expanded}`.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `items` | `std::vector<TreeItem>` | empty | Depth first. `TreeItem{key, label, depth, hasChildren, icon, color}`; `icon` is an index into `icons` (`-1`: none), `color` a `ThemeColor` for the label (unset: `Text`; say what it means in words too). |
| `expanded` | `std::vector<std::uint64_t>` | empty | Keys of the expanded items. |
| `selected` | `std::optional<std::uint64_t>` | none | The selected item's key; with a `selection` mode, the current item's. |
| `selection` | `ItemSelection` | mode `None` | Set its `mode` to let the user choose several items (above). |
| `textSize` | `float` | `0` | Text size, pixels per em. 0: the theme's `textSize`. |
| `indent` | `float` | `16` | Pixels per depth level. |
| `draggable` | `bool` | `false` | Rows can be dragged onto other rows (`TreeMoveRequested`, above). |
| `dragOut` | `bool` | `false` | Items can be dragged out of the tree: `TreeItemDragged{key, position, released, cancelled, keys}` (`keys` as in `TreeMoveRequested`) in every update of such a drag (window pixels), at its release and when Escape cancels it. The application shows what would happen and does it. |
| `icons` | `std::vector<TreeIcon>` | empty | Drawings shown before the labels. `TreeIcon{path, stroke, color}`: a `Path` on a 16 x 16 square (scaled to the text size), drawn as lines `stroke` wide or filled (`0`), in `color` or the theme's `TextDim`; on the selected row in `TextOnAccent`, as the label. |

Functions: `moveTreeItem(tree, key, target, place)` and `moveTreeItems(tree, keys, target, place)` (above); `treeExpanded(view, key)`; `setTreeExpanded(tree, key, expanded)` (expanding also
expands the item's ancestors, so it is shown); `treeRow(tree, key)` (the row entity, invalid
while the item is not shown, scrolled away in a long tree, or `tree` is invalid; rows follow
`items` and scrolling at the next `updateWidgets`).

<!-- guide-example: tree-view -->
```cpp
const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(240), .title = "Project"});
const flecs::entity scroll = plum::spawn(
    window,
    plum::ScrollContainer{},
    plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .align = plum::LayoutAlign::Stretch},
    plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(150)});
// Items depth first; each one's key identifies it (a database id, an entity id...).
const flecs::entity tree = plum::spawn(scroll,
                                       plum::TreeView{.items = {{.key = 1, .label = "src"},
                                                                {.key = 2, .label = "main.cpp", .depth = 1},
                                                                {.key = 3, .label = "ui", .depth = 1},
                                                                {.key = 4, .label = "button.cpp", .depth = 2},
                                                                {.key = 5, .label = "tree.cpp", .depth = 2},
                                                                {.key = 6, .label = "assets", .hasChildren = true},
                                                                {.key = 7, .label = "README.md"}},
                                                      .expanded = {1, 3},
                                                      .selected = 4});
const plum::State<std::string> chosen{"button.cpp"};
plum::bindText(plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim), [chosen] { return chosen.get(); });
tree.observe<plum::TreeSelectionChanged>([chosen](flecs::entity self, plum::TreeSelectionChanged& changed) {
  const std::vector<plum::TreeItem>& items = self.get<plum::TreeView>().items;
  chosen.set(std::ranges::find(items, changed.key, &plum::TreeItem::key)->label);
});
// "assets" has no items below it yet (hasChildren shows its arrow): they are added the
// first time it opens.
tree.observe<plum::TreeToggled>([](flecs::entity self, plum::TreeToggled& opened) {
  plum::TreeView& view = self.ensure<plum::TreeView>();
  const auto assets = std::ranges::find(view.items, std::uint64_t{6}, &plum::TreeItem::key);
  if (opened.key == 6 && opened.expanded && (assets + 1 == view.items.end() || (assets + 1)->depth == 0)) {
    view.items.insert(assets + 1, {{.key = 8, .label = "icon.png", .depth = 1}, {.key = 9, .label = "font.ttf", .depth = 1}});
    self.modified<plum::TreeView>();
  }
});
```

<img src="images/tree-view.png" width="304" alt="A tree view with an expanded folder and a selected file">
<!-- /guide-example -->

#### `ListView`

**data** · `ecs/list_view.hpp`, `ecs/selection.hpp`

A long list: the rows of a `State<std::vector<T>>`, made only for what a scroll container
shows and a few more on each side, so a list of 100000 items costs what its visible rows
cost. `bindList` takes what [`bindEach`](#lists-bindeach) takes:

```cpp
plum::bindList(list, items, [](const Item& i) { return i.id; },
               [](flecs::entity list, plum::State<Item> item) { return makeRow(list, item); });
```

- A fifth argument, `text(item)`, lets the user type to go to an item: `&Item::title`, or a function
  (called for many items: return a reference or a `string_view` where you can).
- `list` becomes a `ListView` and a column (unless it has a `LayoutContainer`). It may be the
  `ScrollContainer` itself or be anywhere in one, turned or not, with other content before and
  after its rows. Outside a vertical `ScrollContainer` every item gets a row.
- **All rows have one height**, `rowHeight` or measured from the first rows, unless you choose
  otherwise: see *Rows of different heights* below.
- **Rows come and go.** A row that scrolls away is deleted, and made again by `makeRow` when it
  comes back: keep what has to last in the item, not in the row. A row that has or holds the
  focus or the press, and the current item's row, stay. New rows are complete (bindings run,
  laid out) in the frame they come into view, also after a jump.
- `makeRow`'s `item` and `index` States, writing back with `item.mutate(...)` and equal keys
  work as in `bindEach`, and so does `FocusMovesToNextRow` on `list` (the focus of a row that can
  be selected goes to the current item's row in any case). A change written after the row is gone
  (from a timer, say) is lost: change the list instead.
- Binding again replaces the rows; `clone()` copies the list's look, not its items.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `selection` | `ItemSelection` | none | What is selected, see below. |
| `rowHeight` | `float` | `0` | The rows' height without the gap; `0`: as high as the first rows are. |
| `fitRows` | `bool` | `false` | Each row is as high as its content. |

**Rows of different heights.** Either the engine finds the heights or you give them:

| | How | What to know |
|---|---|---|
| The engine | `.fitRows = true`, and rows whose height fits their content (`LayoutItem{SizeRule::grow(), SizeRule::fit()}`, texts with `wrap`) | A row is measured when it comes into view. Those not seen yet count as `rowHeight`, or as the average of the first ones if that is `0`, so the scrollbar may correct itself a little while the user scrolls. What is in view stays in its place. |
| You | `rowHeights(height)` after the key: `height(item)` is the row's height in pixels | Every place is exact at once. A row is as high as you say, whatever is in it. `height` is called for every item when the list changes, and again when a `State` it reads does. |

```cpp
plum::bindList(list, messages, &Message::id,
               plum::rowHeights([zoom](const Message& m) { return (m.photo ? 160.0F : 32.0F) * zoom.get(); }),
               makeRow);
```

Measured heights belong to the items, by key: they last while the list is sorted, filtered or
changed. Another width of the list or text size of the theme measures the rows anew. Rows of one
height remain the cheapest, and the other two cost about as little: only what is in view is
looked at.

**Selection.** `ItemSelection{mode, keys, current, anchor}` is plain data: which items are
chosen, by `itemKey(key)` (numbers and enums as they are, texts hashed). `mode` is
`SelectionMode::None` (rows are the application's alone), `Single` or `Multiple`. Bind it
(`bind(list, &ListView::selection, state)`) or read it in the events. `current` is where the
user is; set from code, it is scrolled into view. When the current item is removed, the one
in its place becomes current; other keys of removed items stay in `keys` until you take them
out. `isSelected`, `selectItem` and `selectAllItems` work on it anywhere, for lists of your own.

| Input | Effect |
|---|---|
| Click | Selects the item; with Ctrl (Cmd on a Mac) adds or removes it, with Shift takes all from the anchor. |
| Double click, Enter | `ListActivated` |
| Up, Down, PageUp, PageDown, Home, End | Go and select; with Shift extend; with Ctrl (not on a Mac) only go. Cmd+Up/Down on a Mac: the ends. |
| Space | Selects the current item; in `Multiple` adds or removes it, with Shift extends. |
| Ctrl+A (Cmd+A) | Selects all (`Multiple`). |
| Typing | With `bindList`'s `text`: selects the next item whose text starts with what was typed within a second of each other, ASCII letters in either case. A space selects and is not part of it; typing in a text field in a row stays there. |

The list is one Tab stop; while the focus is in it these keys do not scroll the container.
Clicks and keys a control in a row handles (a button, a text field) stay the control's.
Selected rows get the tag `RowSelected` and a tint in the theme's `Selection` color, hovered
ones a lighter one; every row has `ListRow{key, index}`.

`scrollToItem(list, key)` scrolls an item into view whether it has a row or not;
`listRow(list, key)` is its row, invalid while it has none. Events: `ListSelectionChanged` and
`ListActivated`, both `{key, index}`, on the list, for what the user did. The recipe
[A long list](#a-long-list) shows it all.

#### `TableView`

**data** · `ecs/table_view.hpp`, `ecs/selection.hpp`

A table: a row per item of a `State<std::vector<T>>` under a header, with rows only for what
is in view, as in a [`ListView`](#listview). `bindTable` takes the items, their key and one
function per column:

```cpp
plum::bindTable(table, files, &File::id,
                &File::name,                                               // a text of the item
                [](const File& f) { return std::to_string(f.size); },
                [](flecs::entity cell, const plum::State<File>& file) {    // any widgets
                  plum::spawn(cell, plum::Checkbox{.checked = file.peek().shared});
                });
```

- A function of the item gives a text, which follows the item. One of `(cell, item)` or
  `(cell, item, index)` fills the cell, a row that clips what does not fit; `item` is the row's
  own `State`, as in `bindList`: what is written to it goes into the list.
- The table scrolls in itself, both ways: give its `LayoutItem` a height, fixed or `grow()`
  (without a `LayoutItem` it is as wide as its container and 200 pixels high). It has no box of
  its own: add `surface(...)`.
- **The header stays** while the rows scroll and follows them sideways.
- What the list's section says about rows, keys, `makeRow`, heights, binding again and copies
  holds here too.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `columns` | `std::vector<TableColumn>` | empty | See below; may change at any time. |
| `selection` | `ItemSelection` | none | As in a list, with the same mouse and keys. |
| `sort` | `TableSort{column, descending}` | none (`-1`) | Which column the header shows as sorted by. |
| `rowHeight` | `float` | `0` | `0`: as high as the first rows are. |
| `fitRows` | `bool` | `false` | Each row is as high as its highest cell, and texts wrap in their columns; see below. |
| `textSize` | `float` | `0` | Text size of titles and text cells; `0`: the theme's. |
| `widths` | `std::vector<float>` | empty | The widths the user gave columns; `0` or missing: the column's own. |
| `order` | `std::vector<int>` | empty | The columns' numbers in the order they are shown; empty: as in `columns`. |
| `columnWidth` | `float(int column, float room)` | none | Gives columns their widths in a table `room` pixels wide; `0`: the column's own rule. Asked at each update: keep it short. |
| `reorderable` | `bool` | `false` | The user may move columns. |
| `frozenColumns` | `int` | `0` | How many of the first columns shown stay while the others scroll sideways. |
| `cellCursor` | `bool` | `false` | The keyboard goes from cell to cell, see below. |
| `cursorColumn` | `int` | `-1` | The column the cursor is in, by its number (what is no column: the first one shown); its row is `selection.current`. |

| `TableColumn` | Default | Meaning |
|---|---|---|
| `title` | empty | Shown in the header, cut off where it does not fit. |
| `width` | `grow()` | `fixed(px)`, `percent(p)` of the table, or `grow(weight)`: a share of what is left, or `fit()`: as wide as the title and the widest content seen so far, see below. |
| `minWidth` | `40` | When the columns do not fit, the table scrolls sideways. |
| `resizable` | `true` | The user may drag the line after it. |
| `sortable` | `false` | Its header asks for sorting. |
| `align` | `Start` | Of title and cells; `End` for numbers. |
| `key` | empty | What [`Persist`](#settings-kept-between-runs) knows it by; empty: its title. |

**Sorting is the application's.** A click on a sortable header (or Enter, Space or a screen
reader's press) only emits `TableSortRequested{sort}`: rising first, falling when the table
already shows that column rising. Sort the items and set `TableView::sort`; the selection stays
with its items, by key.

**Widths.** Dragging the line after a column sets its width and emits
`TableColumnResized{column, width}`; growing columns before it keep the width they have then. A
double click on the line gives a column its own width back.

**Rows or columns as large as their content.** Usually one is given and the other fits:

- *You give the widths, the rows fit.* With `fitRows` texts wrap in their columns and a row is as
  high as its highest cell; the cells' contents begin at the top. Widths come from the columns'
  rules, from `columnWidth` or from the user, and rows follow when they change. As in a list, only
  rows in view are measured.
- *You give the heights, the columns fit.* `rowHeights(height)` after the key gives each row its
  height, as [in a list](#listview); without it all have `rowHeight`. A column with the width
  `SizeRule::fit()` is as wide as its title and the widest cell the user has seen, without
  wrapping: it grows when a wider one comes into view and never gets narrower while the table
  scrolls. It is measured anew when the columns, their text size or the bound items are others,
  and when the user double clicks the line after it.

```cpp
plum::bindTable(table, files, &File::id, plum::rowHeights([](const File& f) { return f.preview ? 64.0F : 24.0F; }),
                &File::name, preview);
```

Both together work too: a column that fits keeps its texts on one line, the others wrap.

<!-- guide-example: table-rows -->
```cpp
const plum::State<std::vector<Remark>> remarks{{{1, "Ada", "Looks good."},
                                                {2, "Grace", "The second page needs a shorter title: it wraps on small screens."},
                                                {3, "Barbara", "Agreed, and the picture could go."}}};
const flecs::entity table = plum::spawn(
    root,
    plum::TableView{.columns = {{.title = "By", .width = plum::SizeRule::fit()},  // as wide as the longest name
                                {.title = "Remark"}},                             // the rest, and wraps
                    .selection = {.mode = plum::SelectionMode::Single},
                    .fitRows = true},  // each row as high as its texts
    plum::LayoutItem{plum::SizeRule::fixed(300), plum::SizeRule::fixed(170)},
    plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Control));
plum::bindTable(table, remarks, &Remark::id, &Remark::by, &Remark::text);
```

<img src="images/table-rows.png" width="364" alt="A table whose rows are as high as their wrapped texts">
<!-- /guide-example -->

**Order.** With `reorderable` the user drags a header to another place, with a line showing
where the column would go; Escape ends the drag without a move. The table does it itself, in
`order`, and emits `TableColumnMoved{column, from, to}`. **A column keeps its number**, its
place in `columns`: in `sort`, `widths`, the events, `tableCell`, `tableHeader` and the functions
given to `bindTable`. Your code need not know that columns moved. An `order` from an older
version of the program does no harm: columns it lacks come last, numbers that are no column do
not count.

With `Persist` widths and order come back at the next start, by the columns' keys, and so does
where the table was scrolled to.

**Frozen columns.** The first `frozenColumns` columns *as shown* stay at the left, header
included, and the others go under them; a line marks the edge while something is there. A column
the user drags in front of them is frozen instead of the one it pushes out. What gets the focus
under a frozen column is scrolled out from there. The others always keep room to scroll in, 80
pixels or half of a narrower table: frozen columns that would take it scroll along until the
table is wide enough.

<!-- guide-example: table-columns -->
```cpp
const plum::State<std::vector<City>> cities{{{"Lisbon", "Portugal", 546, -1200},
                                             {"Prague", "Czechia", 1357, 870},
                                             {"Tallinn", "Estonia", 461, 1219},
                                             {"Valencia", "Spain", 808, -138}}};
const flecs::entity table = plum::spawn(
    root,
    plum::TableView{.columns = {{.title = "City", .width = plum::SizeRule::fixed(90)},
                                {.title = "Country", .width = plum::SizeRule::fixed(110)},
                                {.title = "Thousands", .width = plum::SizeRule::fixed(100), .align = plum::LayoutJustify::End},
                                {.title = "Founded", .width = plum::SizeRule::fixed(100), .align = plum::LayoutJustify::End}},
                    .selection = {.mode = plum::SelectionMode::Single, .keys = {plum::itemKey("Prague")}},
                    .reorderable = true,   // drag a header, or Alt+Left and Alt+Right in it
                    .frozenColumns = 1},   // the city stays while the rest scrolls sideways
    plum::LayoutItem{plum::SizeRule::fixed(300), plum::SizeRule::fixed(150)},
    plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Control));
plum::bindTable(
    table, cities, &City::name, &City::name, &City::country,
    [](const City& c) { return std::to_string(c.people); },
    [](const City& c) { return std::to_string(c.founded); });
```

<img src="images/table-columns.png" width="364" alt="A table scrolled sideways under its first column">
<!-- /guide-example -->

**Keyboard.** The header is one Tab stop, the rows are the next (with a selection):

| Key in the header | Effect |
|---|---|
| Left, Right, Home, End | To the next, first or last column that can be sorted, resized or moved. |
| Enter, Space | Asks for sorting. |
| Shift+Left, Shift+Right | Makes the column 16 pixels narrower or wider. |
| Alt+Left, Alt+Right | Moves the column one place (`reorderable`; screen readers offer it too). |

**A cell cursor.** With `cellCursor` the focus is on a cell and not on a row, and screen readers
read that cell. It works with every selection mode; with `None` there is a cursor and nothing to
select.

| Key on a cell | Effect |
|---|---|
| Left, Right | To the cell beside it, as the columns are shown. |
| Home, End | To the first or last cell of the row (on a Mac also Cmd+Left, Cmd+Right). |
| Ctrl+Home, Ctrl+End (Cmd on a Mac) | To the first or last cell of the table. |
| Up, Down, PageUp, PageDown | As in a list, in the same column: they select the row, with Shift extend, with Ctrl only go. |
| Space, Ctrl+A | Select rows, as in a list. |
| Enter, F2 | To the first control in the cell (a checkbox, a button). Without one Enter is `ListActivated`. |
| Escape in a control | Back to its cell. |
| Tab | Out of the table; in a control to the next one in its cell first. |

This is the grid pattern of the web (ARIA): the table is one Tab stop however many checkboxes it
has. Without the cursor Tab goes through the controls of all rows in view. An arrow key that the
control has no use for goes on from its cell, so a checkbox need not be left with Escape.

A press puts the cursor on the cell under the pointer, also when it is a control's. The cursor
stays with its item and its column when rows are sorted, columns moved or the cell is scrolled out of
view; when its item goes, it goes to the one in its place. `TableCursorMoved{key, index, column}`
says that the user moved it, `tableCursor(table)` where it is, and
`goToTableCell(table, key, column)` puts it, with the focus, on any cell.

**Editing in the cells.** Give `bindTable` an `editable(get, set)` for a column instead of a function
that gives a text: `get(item)` is that function, `set(item, typed)` puts what the user typed into the
item, and with it into the list. For a member that is a text and may be any, `editable(&Track::title)`
does.

<!-- guide-example: table-editing -->
```cpp
const plum::State<std::vector<Stock>> shelf{{{1, "Apples", 120}, {2, "Pears", 80}, {3, "Plums", 45}}};
const flecs::entity table = plum::spawn(
    root,
    plum::TableView{.columns = {{.title = "Item"},
                                {.title = "Count", .width = plum::SizeRule::fixed(90), .align = plum::LayoutJustify::End}},
                    .selection = {.mode = plum::SelectionMode::Single},
                    .cellCursor = true},  // the keyboard goes from cell to cell
    plum::LayoutItem{plum::SizeRule::fixed(300), plum::SizeRule::fixed(150)},
    plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Control));
plum::bindTable(
    table, shelf, &Stock::id,
    plum::editable(&Stock::item),  // any text will do
    plum::editable([](const Stock& s) { return std::to_string(s.count); },
                   [](Stock& s, const std::string& typed) -> std::string {
                     const char* end = typed.data() + typed.size();
                     const auto [rest, failed] = std::from_chars(typed.data(), end, s.count);
                     return failed == std::errc{} && rest == end ? "" : "A whole number, please";
                   }));
```

<img src="images/table-editing.png" width="364" alt="A table with a count being edited">
<!-- /guide-example -->

`set` may refuse: by returning a `bool` false, or a `std::string` that says why (empty: taken). The
item then stays as it was, and the cell stays open and shows the reason until the text changes. `set`
is called when the user is done with the cell, not while they type, and not at all when they changed
nothing.

| Key, on a cell or in it | Effect |
|---|---|
| F2, a double click | Opens the cell, with all of its text selected. Without a cell cursor F2 opens the first editable cell of the row. |
| Enter on the cursor's cell | The same; `ListActivated` and going to a control stay for the cells that are not editable. Without a cell cursor Enter is always `ListActivated`. |
| Typing on the cursor's cell | Opens it with what is typed in place of its text. (An input method composes once the cell is open: use F2 or Enter.) |
| Enter, Shift+Enter in it | Takes the text and goes a row down or up. |
| Tab, Shift+Tab in it | Takes the text and opens the next or previous editable cell, from the end of a row in the next one. |
| Escape in it | Leaves the item as it was. |

Going elsewhere, by a click for instance, takes the text too; when it is refused then, the cell stays
open with the reason, but does not take the focus back. Undo (Ctrl+Z) in an open cell is the field's own.

`TableCellEdited{key, index, column}` says that a cell was edited, after the item has the text. That
is the place to save, to record an undo step, or to sort anew: the keyboard goes on from the item
wherever it is then. An open cell stays open while it is scrolled out of view, columns are moved or
`items` is replaced, as long as its item is in it. `editTableCell(table, key, column)` opens a cell
from code, of an item just added for instance.

Events: the five above, and `ListSelectionChanged` and `ListActivated` on the table.
`scrollToItem(table, key)` and `listRow(table, key)` work as for lists;
`tableCell(table, key, column)` and `tableHeader(table, column)` are the parts (the header
takes a `Tooltip`). The recipe [A table](#a-table) shows it with sorting.

#### `ReorderableChildren`

**data** · `ecs/widgets.hpp`

On a container: its laid-out children (also ones added later) become `Draggable` +
`DropTarget` of `kind`. A drop puts the dragged child before or after the target (by
which half of it the pointer is over, along the container's direction) and emits
`Reordered{moved}` on the container. A dragged child keeps its slot and draws above the
others. With a [`LayoutTransition`](#layouttransition) on the container the children ease to their new places
after the drop.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `kind` | `std::string` | `"reorder"` | The drop kind its children use; give lists different kinds to keep their rows apart. |

## Events

flecs events are emitted on one entity; subscribe on that entity with
`entity.observe<Event>([](Event& e) { ... })` (or `[] { ... }` for empty events). The
callback can also take the entity it observes first: `[](flecs::entity self, Event& e)`
(`[](flecs::entity self)` for empty events). Prefer that over capturing the entity
itself; capture only the other entities the callback changes.

| Event | Emitted by | When |
|---|---|---|
| `Click{position, handled, modifiers}` | `PointerInteraction`, `FocusManager` | Pressed and released on the same `Interactive` entity, or Enter/Space while focused; `modifiers`: the keys held then. Bubbles (see below). |
| `MiddleClick{position, handled}` | `PointerInteraction` | The middle button was pressed and released on the same `Interactive` entity. Bubbles like `Click`; changes neither focus nor `Pressed`. A closable tab asks to be closed. |
| `ContextRequested{position, handled}` | `PointerInteraction`, `FocusManager` | A right-button press (`PointerState::secondaryPresses`; with the Mac shortcut style also Ctrl+click: `UiSystem` runs the pointer through `ContextClicks` first, so the press, its release and the click never reach anything else), or Shift+F10 / the Menu key on the focused entity. Bubbles from the `Interactive` entity under the pointer, else the window there, else the root (not from behind a modal). `ContextMenu` handles it. |
| `MenuChosen{index, path, id, role, handled}` | `ContextMenu`, `MenuBar` | An enabled item without a submenu was chosen (click, Enter or Space; in a `MenuBar` also its shortcut and the system's menu bar). `index` within its own menu; `path` from the top menu (of a `MenuBar`: from the menu in the bar) down (`path.back() == index`); `id`, `role`: the item's. Set `handled` to replace what a role does by itself (Quit). Edit commands only when nothing with the focus used them. |
| `DragStart{target, position, pointer}` | `PointerInteraction` | On a `Draggable` entity when the pointer has moved past its threshold. `position`: the target's position before the drag. |
| `DragMove{target, position, pointer, snapPoint}` | `PointerInteraction` | Each frame the target moves; `position` is the new (already written) position; `snapPoint`: the `SnapPoint` it sits on, if any. |
| `DragEnd{target, position, dropTarget, pointer, snapPoint}` | `PointerInteraction` | Release, or the target was deleted / `Draggable` removed mid-drag. `dropTarget`: the `DropTarget` that got the `Drop`, if any; `pointer`: where the pointer was at the end (window pixels, possibly outside the window); `snapPoint`: the `SnapPoint` it was snapped to, if any. |
| `DragEnter{dragged, handle}`, `DragLeave{dragged, handle}` | `PointerInteraction` | On a `DropTarget` when a droppable drag moves onto / off it. `dragged` is what moves, `handle` the `Draggable`. |
| `WheelTurned{steps, position, local, modifiers}` | `ScrollInteraction` | On a `TakesWheel` entity when the wheel turns over it, once per frame. `steps` as `PointerState::wheel` (y > 0: away from the user; Shift+wheel arrives as x); `local`: the pointer in its own space. |
| `Drop{dragged, handle, position, local}` | `PointerInteraction` | On the `DropTarget` under the pointer at release (before `DragEnd`). `local`: in the target's space (top-left origin if laid out). |
| `FilesDropped{paths, others, position, local}` | `PointerInteraction` | On the `FileDropTarget` that files from another program were dropped on. `paths`: those it takes; `others`: dropped with them, but not of its `extensions`. |
| `SnapEnter{dragged, handle}`, `SnapLeave{dragged, handle}` | `PointerInteraction` | On a `SnapPoint` when a drag starts / stops snapping to it. |
| `Snapped{dragged, handle}` | `PointerInteraction` | On the `SnapPoint` an item was released on (before `Drop` and `DragEnd`); the item now has `(SnappedTo, point)`. |
| `Unsnapped{dragged, handle}` | `PointerInteraction` | On a `SnapPoint` when a drag takes its snapped item away. |
| `FocusGained`, `FocusLost` | `FocusManager` | Focus moves. |
| `AdjustRequested{steps, value}` | accessibility | A screen reader wants another value of an `Adjustable` control with an `Accessible::number`: `steps` up (1) or down (-1), or `value`, which may be outside the control's range. Does not bubble. |
| `CloseRequested{reason}` | `FocusManager`, `PointerInteraction` | On a `Modal` whose flags allow it: Escape (`CloseReason::Escape`) or a press outside it (`CloseReason::OutsideClick`). Observe it to close the modal. |
| `KeyInput{event, handled}` | `FocusManager` | A key event (not Tab) for the focused entity, bubbling up; with nothing focused it goes to the root. `event.key`, `.place`, `.action`, `.modifiers` ([keys and keyboard layouts](#keys-and-keyboard-layouts)). |
| `GamepadInput{event, handled}` | `FocusManager` | A gamepad's button went down or up, or one came or went ([gamepads](#gamepads)); bubbles like `KeyInput`. Handled: it neither moves the focus nor presses anything. |
| `TextInput{codepoint, handled}` | `FocusManager` | A typed character (keyboard layout applied), routed like `KeyInput`. |
| `TextComposition{text, caret, clauseStart, clauseEnd, handled}` | `FocusManager` | The text an [input method](#input-methods) is composing changed (empty: it ended), routed like `KeyInput`; not sent while nothing has focus. |
| `TextChanged` | text field | After every edit. |
| `TextSubmitted` | text field | Enter (single-line) or Ctrl+Enter (Mac: Cmd+Enter) (multi-line). |
| `Toggled{on}` | `Checkbox`, `ToggleSwitch` | The user toggled it (click, Enter, Space). |
| `SelectionChanged{index}` | `Dropdown`, `RadioGroup` | The user chose another option. |
| `TreeSelectionChanged{key}` | `TreeView` | The user selected another item (click, arrow keys, typing), or changed which are chosen (`TreeView::selection`). |
| `TreeToggled{key, expanded}` | `TreeView` | The user expanded or collapsed an item (its arrow, a double click, Right/Left). Add lazily loaded children here. |
| `TreeActivated{key}` | `TreeView` | The user activated an item: Enter or a double click. |
| `ListSelectionChanged{key, index}` | `ListView`, `TableView` | The user changed what is selected; the widget's `selection` has it, the event the item clicked or gone to. |
| `ListActivated{key, index}` | `ListView`, `TableView` | The user activated an item: Enter or a double click. |
| `TableSortRequested{sort}` | `TableView` | The user clicked or activated a sortable header. Sort the items and set `TableView::sort`. |
| `TableColumnResized{column, width}` | `TableView` | The user set the width of a column (`0`: its own again); `TableView::widths` has it. |
| `TableColumnMoved{column, from, to}` | `TableView` (`reorderable`) | The user moved a column; `TableView::order` has it. `from`, `to`: places as shown. |
| `TableCursorMoved{key, index, column}` | `TableView` (`cellCursor`) | The user went to another cell; `tableCursor(table)` has it. |
| `TableCellEdited{key, index, column}` | `TableView` (`editable()`) | The user edited a cell, and its item has the text now. |
| `TreeItemDragged{key, position, released, cancelled, keys}` | `TreeView` (`dragOut`) | The user drags item `key` (and with it `keys`; the pointer is at `position`), let it go (`released`) or pressed Escape (`cancelled`: take back what was shown; nothing more comes for this drag). |
| `TreeMoveRequested{key, target, place, keys}` | `TreeView` (`draggable`) | The user dropped item `key` before, after or inside item `target`, or asked for it by Alt+arrows or a screen reader (never onto what is moved or into its subtree). `keys`: all items to move, when several are chosen. `moveTreeItem()` and `moveTreeItems()` move them in `items`. |
| `TabDockRequested{index, stack, side, tabs}` | `Tabs` in a `DockSpace` | Tab `index` of `tabs` was released over `stack` off the bars: dock it at `side` (`dockTab`). Arrives at the `DockSpace`. |
| `SplitResized{before}` | `SplitPane` | The user moved the divider after pane `before` (pointer, arrow keys, screen reader) or double-clicked it to bring the original shares back; `ratios` are written already. |
| `TabCloseRequested{index, tabs}` | `Tabs` (`closable`) | The user asked to close tab `index` of `tabs` (its close button, or Delete while focused). `closeTab()` closes it. |
| `TabDetachRequested{index, screenPosition, tabs}` | `Tabs` (`detachable`) | Tab `index` of `tabs` was dragged out of its bar onto no other bar (nor a dock space's stack). `detachTab()` gives it a window. Requests of a dock space's stacks arrive at the `DockSpace`. |
| `TabMoveRequested{index, to, at, tabs}` | `Tabs` (`detachable`) | Tab `index` of `tabs` was dragged onto the bar of `to`, to be its tab `at`. `moveTab()` moves it. |
| `TabMoved{from, to}` | `Tabs` (`reorderable`) | The user moved tab `from` to position `to`, by dragging or by Ctrl+Shift+arrow (labels, pages and selection already follow). |
| `LinkOpened` | links (`Link`, `TextSpan::url`) | A link was used; bubbles, after the frame's other events. Unless `handled` is set, its `url` opens in the browser (`links.hpp`). |
| `UserAction` | `PointerInteraction`, `FocusManager`, accessibility, `emitUserAction(target)` | One separate action of the user: a pointer press (primary or secondary; on what it hit, else the root), a key press that is not a repeat while no text field has focus (on the focused entity, else the modal or the root), a gamepad button going down (likewise), a screen-reader action (on its entity), or the application's own input reported with `emitUserAction` (other devices). Delivered to the target and each of its ancestors (`interaction.hpp`). `useUndoStack` ends merging at each one inside its scope. |
| `AnimationFinished{field}` | field animations | A `Tween` or `Keyframes` ended, or a `Transition` or `Spring` arrived (`event.is(field)`). See [Animation](#animation). |

Events reach only observers registered *on that entity* (`entity.observe`); world-level
`world.observer<T>().event<E>()` observers do not see them.

**Bubbling.** `Click`, `KeyInput` and `TextInput` are emitted on their target, then on its
parent, grandparent... until an observer sets `handled = true` (`bubble(entity, event)`
does this for your own events). So a list can observe `Click` once for all its rows, and
observers on the scene root receive every key nobody used: **global shortcuts** (those of a [`MenuBar`](#menubar)'s items come after them). With
nothing focused, keys and text go straight to the root. A focused text field handles
typing and its editing keys; shortcuts it does not know (Ctrl+S; on a Mac Cmd+S or any
Ctrl combination) bubble on. Check application shortcuts with
`plum::primaryModifier(input.event.modifiers, plum::shortcutStyleOf(world))`, which is
Cmd on a Mac and Ctrl elsewhere (`wordModifier` likewise gives Option or Ctrl).
**Escape** that nobody handled clears focus (a text field uses the first Escape to
collapse a selection). `PointerState::modifiers` holds Shift/Ctrl/Alt/Super at the
sample, so clicks can check them; text fields extend the selection on Shift+click.

## Recipes

Each recipe's code is what produced the picture next to it (see
[Keeping this guide current](#keeping-this-guide-current)); `world` is the flecs world and
`root` the scene root. `tests/docs_examples_test.cpp` runs the recipes and checks that they
behave as described.

### A button

<!-- guide-example: recipe-button -->
```cpp
const flecs::entity parent = plum::makeWindow(root, {.align = plum::LayoutAlign::Start, .title = "Two buttons"});
// By hand, in your own color: a row container with a box, and a text child (both are laid
// out, and get a Transform2D, without saying so).
const flecs::entity button =
    plum::spawn(parent,
                plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = {14, 6, 14, 6}},
                plum::BoxVisual{.color = {0.36F, 0.42F, 0.95F, 1.0F}, .cornerRadii = glm::vec4{6}},
                plum::Interactive{},
                plum::Focusable{});
plum::spawn(button, plum::TextVisual{.text = "OK", .size = 16.0F});
button.observe<plum::Click>([](plum::Click&) { /* clicked, by mouse or keyboard */ });

// The same with the building block, in theme colors with hover and press feedback:
const flecs::entity cancel = plum::makeButton(parent, "Cancel", {.textSize = 16.0F});
cancel.observe<plum::Click>([](plum::Click&) { /* ... */ });
```

<img src="images/recipe-button.png" width="165" alt="A hand-built button and a makeButton one">
<!-- /guide-example -->

Hover and press feedback on a hand-built button: `.set<plum::Themed>({.box =
plum::ThemeColor::Raised, .interactive = true})` (and `{.text = plum::ThemeColor::Text}`
on the label); with your own color:
`.set<plum::InteractiveColors>(plum::InteractiveColors::fromBase(color))`.

### Theming

<!-- guide-example: recipe-theming -->
```cpp
// Panels and labels take their colors from the theme...
const flecs::entity panel =
    plum::spawn(root,
                plum::LayoutContainer{.padding = glm::vec4{12}, .gap = 8},
                plum::LayoutItem{},
                plum::BoxVisual{},
                plum::BorderVisual{.width = 1},
                plum::Themed{.box = plum::ThemeColor::Window, .border = plum::ThemeColor::Border});
plum::spawn(panel, plum::TextVisual{.text = "Our brand", .size = 18}, plum::Themed{.text = plum::ThemeColor::Text});
plum::makeButton(panel, "Buy now", {.role = plum::ThemeColor::Accent});
// ...so a new theme restyles them (and the widgets) in the next frame.
plum::Theme brand = plum::Theme::dark();  // or plum::Theme::light()
brand.set(plum::ThemeColor::Accent, {0.9F, 0.4F, 0.1F, 1.0F});
world.set<plum::Theme>(brand);
```

<img src="images/recipe-theming.png" width="178" alt="A themed panel with a brand accent color">
<!-- /guide-example -->

`world.set<plum::Theme>(plum::Theme::light())` switches everything themed to the light
palette the same way.

### A laid-out panel

<!-- guide-example: recipe-panel -->
```cpp
const flecs::entity panel =
    plum::spawn(root,
                plum::Transform2D{.position = {40, 40}},  // the panel itself is placed by hand
                plum::LayoutContainer{.padding = glm::vec4{12}, .gap = 8, .align = plum::LayoutAlign::Stretch},
                plum::LayoutItem{plum::SizeRule::fixed(300), plum::SizeRule::fit()},
                plum::BoxVisual{.color = {0.22F, 0.24F, 0.32F, 1.0F}, .cornerRadii = glm::vec4{8}});
// A row: label on the left, value pushed to the right (pushToEnd). Children of a
// container are laid out by default; LayoutItem only where the sizing differs.
const flecs::entity row =
    plum::spawn(panel, plum::LayoutContainer{.direction = plum::LayoutDirection::Row});
plum::spawn(row, plum::TextVisual{.text = "Volume"});
plum::spawn(row, plum::TextVisual{.text = "80 %"}, plum::LayoutItem{.pushToEnd = true});
// A layout root: UiSystem::update lays it out every frame.
```

<img src="images/recipe-panel.png" width="364" alt="A laid-out panel with a label and a value">
<!-- /guide-example -->

### Composing entities: spawn and bundles

`spawn` and `compose` take component values instead of one `set<C>()` call each, and
bundles name combinations used more than once (see the
[Component reference](#component-reference) introduction).

<!-- guide-example: recipe-spawn -->
```cpp
// A bundle: components that go together, put on the entity in this order.
struct Caption : plum::Bundle {
  plum::TextVisual text{.size = 13};
  plum::Themed theme{.text = plum::ThemeColor::TextDim};
};
// spawn(parent, ...) makes a child with all of them; compose(entity, ...) adds to one.
// surface() is a bundle too: a BoxVisual in a theme color and radius.
const flecs::entity card =
    plum::spawn(root, plum::Transform2D{.position = {40, 40}},
                plum::LayoutContainer{.padding = glm::vec4{12}, .gap = 6, .align = plum::LayoutAlign::Stretch},
                plum::LayoutItem{plum::SizeRule::fixed(220), plum::SizeRule::fit()},
                plum::surface(plum::ThemeColor::Raised, plum::ThemeRadius::Window));
plum::spawn(card, plum::TextVisual{.text = "Storage", .size = 16}, plum::Themed{.text = plum::ThemeColor::Text});
plum::spawn(card, Caption{.text = {.text = "38 GB of 64 GB used", .size = 13}});
const flecs::entity track =
    plum::spawn(card, plum::LayoutContainer{}, plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(6)},
                plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Round));
plum::spawn(track, plum::LayoutItem{plum::SizeRule::percent(60), plum::SizeRule::fixed(6)},
            plum::surface(plum::ThemeColor::Accent, plum::ThemeRadius::Round));
// Placed by hand inside the laid-out card (Floating + Transform2D); an empty component
// such as plum::Floating{} is added as a tag.
plum::spawn(card, plum::floatingAt({200, 18}), plum::BoxVisual{.size = {8, 8}},
            plum::Themed{.box = plum::ThemeColor::Accent, .radius = plum::ThemeRadius::Round});
```

<img src="images/recipe-spawn.png" width="284" alt="A storage card composed with spawn and bundles">
<!-- /guide-example -->

### Templates: one tag, many instances

A tag made once as a template; three instances whose names are their own values
(overrides); a change to the template's dot reaches all three (see
[Templates](#templates)).

<!-- guide-example: recipe-templates -->
```cpp
const flecs::world world = root.world();
// The template: a tag with a dot and a name, made once (a hidden prefab tree).
const flecs::entity tag = plum::makeTemplate(
    world, "Tag",
    plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = {10, 4, 10, 4}, .gap = 6,
                          .align = plum::LayoutAlign::Center},
    plum::surface(plum::ThemeColor::Raised, plum::ThemeRadius::Round));
plum::spawn(tag, plum::LayoutItem{plum::SizeRule::fixed(8), plum::SizeRule::fixed(8)},
            plum::surface(plum::ThemeColor::TextDim, plum::ThemeRadius::Round), plum::Part{"dot"});
plum::makeLabel(tag, "Tag").set<plum::Part>({"name"});

// Instances: plain entities; code finds their parts by name and may override values.
const flecs::entity row = plum::spawn(
    root, plum::Transform2D{.position = {20, 20}},
    plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = glm::vec4{12}, .gap = 8},
    plum::LayoutItem{plum::SizeRule::fit(), plum::SizeRule::fit()});
for (const char* name : {"family", "work", "sports"}) {
  plum::part(plum::instantiate(row, tag), "name").ensure<plum::TextVisual>().text = name;
}
// A change to the template reaches every instance (writeField marks the template changed;
// after set<C>() on a template's entity, call plum::templateChanged(entity)).
plum::writeField<plum::Themed>(plum::part(tag, "dot"), "box", R"(["Accent"])");
```

<img src="images/recipe-templates.png" width="329" alt="Three tags made from one template">
<!-- /guide-example -->

### Variants: one template based on another

A tag and a variant of it, which has a color of its own and a mark before the name. A
change to the base (rounder, wider) reaches both (see
[Variants](#variants-a-template-based-on-another)).

<!-- guide-example: recipe-variants -->
```cpp
const flecs::world world = root.world();
const flecs::entity tag = plum::makeTemplate(
    world, "PlainTag",
    plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = {10, 4, 10, 4}, .gap = 6,
                          .align = plum::LayoutAlign::Center},
    plum::surface(plum::ThemeColor::Raised));
plum::makeLabel(tag, "Tag").set<plum::Part>({"name"});

// The variant: a template of its own that follows the tag, except for its color, its
// name and the mark it adds.
const flecs::entity urgent = plum::makeVariant(world, "UrgentTag", tag);
plum::writeField<plum::Themed>(urgent, "box", R"(["Danger"])");
plum::writeField<plum::TextVisual>(plum::part(urgent, "name"), "text", "\"Urgent\"");
plum::makeLabel(urgent, "!").set<plum::Part>({"mark"});

const flecs::entity row = plum::spawn(
    root, plum::Transform2D{.position = {20, 20}},
    plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = glm::vec4{12}, .gap = 8},
    plum::LayoutItem{plum::SizeRule::fit(), plum::SizeRule::fit()});
plum::instantiate(row, tag);
plum::instantiate(row, urgent);
// Round corners for the tag: the variant and its instances get them too.
plum::writeField<plum::Themed>(tag, "radius", R"(["Round"])");
```

<img src="images/recipe-variants.png" width="221" alt="A tag and its variant">
<!-- /guide-example -->

### Template groups: a theme that builds things another way

A name plate and another version of it, which a theme shows
(see [Template groups](#template-groups-other-versions-for-a-theme)).

<!-- guide-example: recipe-template-groups -->
```cpp
const flecs::world world = root.world();
// The regular template: what code and other templates refer to.
const flecs::entity plate = plum::makeTemplate(
    world, "NamePlate", plum::LayoutContainer{.padding = {10, 4, 10, 4}, .align = plum::LayoutAlign::Center},
    plum::surface(plum::ThemeColor::Raised));
plum::makeLabel(plate, "Name").set<plum::Part>({"name"});

// The group's version of it, built differently: the name in a frame, over a ribbon. Parts
// that are the same in both have the same name.
const flecs::entity medieval = plum::makeTemplateGroup(world, "Medieval");
const flecs::entity ornate = plum::makeGroupTemplate(
    medieval, "NamePlate",
    plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .padding = glm::vec4{4}, .gap = 3, .align = plum::LayoutAlign::Stretch},
    plum::surface(plum::ThemeColor::Accent, plum::ThemeRadius::Window));
const flecs::entity frame = plum::spawn(ornate, plum::LayoutContainer{.padding = {14, 6, 14, 6}},
                                        plum::surface(plum::ThemeColor::Surface), plum::Part{"frame"});
plum::makeLabel(frame, "Name").set<plum::Part>({"name"});
plum::spawn(ornate, plum::LayoutItem{.height = plum::SizeRule::fixed(4)},
            plum::surface(plum::ThemeColor::Danger, plum::ThemeRadius::Round), plum::Part{"ribbon"});

// The group goes with a theme: useTheme(world, "Castle") enables it, another theme takes
// it back. A program can enable it as well: enableTemplateGroup(medieval).
plum::setTheme(world, "Castle", plum::Theme::dark());
plum::setThemeTemplateGroups(world, "Castle", {"Medieval"});
plum::useTheme(world, "Castle");

const flecs::entity row = plum::spawn(
    root, plum::Transform2D{.position = {20, 20}},
    plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = glm::vec4{12}, .gap = 8},
    plum::LayoutItem{plum::SizeRule::fit(), plum::SizeRule::fit()});
for (const char* name : {"Ada", "Grace"}) {
  // An instance of the version that is shown, whichever that is; the name is its own.
  plum::part(plum::instantiate(row, plate), "name").ensure<plum::TextVisual>().text = name;
}
```

<img src="images/recipe-template-groups.png" width="239" alt="Two name plates as a theme's template group builds them">
<!-- /guide-example -->

### Behaviors: code behind a template

Two steppers from one template. The template names the behavior `stepper`; the code gets
the parts it needs by name and runs for each instance (see [Behaviors](#behaviors)).

<!-- guide-example: recipe-behaviors -->
```cpp
const flecs::world world = root.world();
// The parts the code needs, by name; a part may be optional.
struct StepperParts {
  plum::PartRef less{"less"};
  plum::PartRef value{"value"};
  plum::PartRef more{"more"};
  plum::PartRef reset{"reset", plum::PartRef::Optional};
};
// The behavior: runs once for every instance of a template that names it.
plum::behavior<StepperParts>(world, "stepper", [](flecs::entity, const StepperParts& parts) {
  const plum::State<int> count{0};
  plum::bindText(parts.value, [count] { return std::to_string(count.get()); });
  parts.less->observe<plum::Click>([count](plum::Click&) { count.set(count.peek() - 1); });
  parts.more->observe<plum::Click>([count](plum::Click&) { count.set(count.peek() + 1); });
  if (parts.reset) {
    parts.reset->observe<plum::Click>([count](plum::Click&) { count.set(0); });
  }
});

// The template: how a stepper looks, and the behavior it wants.
const flecs::entity stepper = plum::makeTemplate(
    world, "Stepper",
    plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = glm::vec4{6}, .gap = 8,
                          .align = plum::LayoutAlign::Center},
    plum::surface(plum::ThemeColor::Window, plum::ThemeRadius::Control), plum::Behaviors{{"stepper"}});
plum::makeButton(stepper, "-").set<plum::Part>({"less"});
plum::makeLabel(stepper, "0").set<plum::Part>({"value"});
plum::makeButton(stepper, "+").set<plum::Part>({"more"});

// Each instance counts on its own.
const flecs::entity row = plum::spawn(
    root, plum::Transform2D{.position = {20, 20}},
    plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .padding = glm::vec4{12}, .gap = 8},
    plum::LayoutItem{plum::SizeRule::fit(), plum::SizeRule::fit()});
plum::instantiate(row, stepper);
plum::instantiate(row, stepper);
```

<img src="images/recipe-behaviors.png" width="317" alt="Two steppers whose buttons work through a behavior">
<!-- /guide-example -->

### Copying an entity with its subtree

`cloneSubtree(source, parent)` (`ecs/clone.hpp`) copies an entity and its subtree as the
last child of `parent` and returns the copy (invalid when either is not alive or `parent`
lies inside `source`). The Inspector's Duplicate and Paste use it.

```cpp
const flecs::entity copy = plum::cloneSubtree(card, panel);
```

- Copied: every component the application sets, described or not, with its value; values
  the engine computes (`LayoutRect`, a button's `Button`), which it recomputes. Left out:
  the engine's bookkeeping (widgets set themselves up again in the copy) and state tags
  (`Hovered`, `Focused`...).
- Children are copied in order, except event handlers (observers are children of their
  entity, and their functions cannot be copied: the copy has none) and the parts of
  components with the `MakesParts` trait (widgets, `ScrollContainer`), which make them
  again. Parts of building blocks (`makeButton`'s label) are copied.
- References to entities of the subtree (`StateFrom::source`, `Button::label`) point at the
  copies in described components; elsewhere they keep pointing at the originals.
- The copy's root gets no name (names are unique among siblings); its descendants keep theirs.

### Dragging: a movable panel and a slider

<!-- guide-example: recipe-dragging -->
```cpp
const flecs::entity panel =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(240), .gap = 10, .draggable = false});
// Drag the panel by its header. The panel is a layout root (laid out by UiSystem), so
// layout leaves its own position alone.
plum::makeLabel(panel, "Drag the panel by this line").set<plum::Draggable>({.target = panel});

// A slider knob on a 200 px track: horizontal only, clamped to the track. The track is no
// container, so layout does not place the knob (inside a container, make it Floating).
const flecs::entity track =
    plum::spawn(panel,
                plum::LayoutItem{plum::SizeRule::fixed(200), plum::SizeRule::fixed(6)},
                plum::BoxVisual{.color = {0.3F, 0.32F, 0.4F, 1.0F}, .cornerRadii = glm::vec4{3}});
const flecs::entity volume = plum::makeLabel(panel, "Volume 60 %", 0.0F, plum::ThemeColor::TextDim);
plum::spawn(track,
            plum::Transform2D{.position = {120, 3}},
            plum::BoxVisual{.size = {14, 14}, .cornerRadii = glm::vec4{7}},
            plum::Draggable{.vertical = false, .min = {0, 3}, .max = {200, 3}, .threshold = 0})
    .observe<plum::DragMove>([volume](plum::DragMove& move) {
      const int percent = static_cast<int>(move.position.x / 2.0F);  // 0..200 px -> 0..100 %
      volume.ensure<plum::TextVisual>().text = "Volume " + std::to_string(percent) + " %";
    });
```

<img src="images/recipe-dragging.png" width="304" alt="A panel dragged by its header and a hand-made slider">
<!-- /guide-example -->

### Drag and drop: a reorderable list

The widget does it all (see Widgets): `list.set<plum::ReorderableChildren>({.kind =
"row"})`. By hand, which also shows the pieces:

<!-- guide-example: recipe-drag-drop -->
```cpp
const flecs::entity list =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(180), .gap = 2, .title = "Drag a row"});
for (const char* item : {"Apples", "Bread", "Cheese", "Dates"}) {
  const flecs::entity row = plum::makeButton(
      list, item, {.role = plum::ThemeColor::Surface, .justify = plum::LayoutJustify::Start});
  // Every row is both draggable and a drop target for rows. Rows are laid out: while one
  // is dragged it keeps its slot; dropped on another row it moves before or after it.
  plum::compose(row, plum::Draggable{.dropKind = "row"}, plum::DropTarget{.accepts = "row"});
  row.observe<plum::Drop>([](flecs::entity self, plum::Drop& drop) {
    if (drop.local.y < self.get<plum::LayoutRect>().size.y * 0.5F) {
      plum::placeBefore(drop.dragged, self);
    } else {
      plum::placeAfter(drop.dragged, self);
    }
  });
}
```

<img src="images/recipe-drag-drop.png" width="244" alt="Rows reordered by drag and drop">
<!-- /guide-example -->

A dragged entity and its children draw above their siblings by themselves, and so does
what it carries: items snapped to it and paths running through them (`CarriedByDrag`). Highlight the
row under a drag with `InteractiveColors` (its `dropTarget` color) or
`has<plum::DropHovered>()`. Inside a scroll container, dragging near its edge scrolls it.

### Widgets: a slider, a dropdown, a reorderable list, a resize grip

`UiSystem` registers and updates them (`registerWidgetComponents(world)` once, then
`updateWidgets(world, renderer)` every frame, by hand). The color picker and the choices (checkbox, toggle switch, radio group) have their
own examples under [Widgets](#widgets).

<!-- guide-example: recipe-widgets -->
```cpp
const flecs::entity panel =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .gap = 10, .title = "Widgets"});
const flecs::entity status = plum::makeLabel(panel, "Change something", 0.0F, plum::ThemeColor::TextDim);
// A slider: the entity is the track (give it a size); a knob is created for it.
plum::spawn(panel,
            plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(6)},
            plum::Slider{.value = 50, .min = 0, .max = 100, .step = 1})
    .observe<plum::ValueChanged>([status](plum::ValueChanged& changed) {
      status.ensure<plum::TextVisual>().text = "Volume " + std::to_string(static_cast<int>(changed.value));
    });
// A dropdown selection.
plum::spawn(panel, plum::Dropdown{.options = {"Low", "Medium", "High"}, .selected = 1})
    .observe<plum::SelectionChanged>([status](plum::SelectionChanged& chosen) {
      status.ensure<plum::TextVisual>().text = "Quality " + std::to_string(chosen.index);
    });
// A list whose rows reorder by drag and drop.
const flecs::entity list = plum::spawn(panel,
                                       plum::LayoutContainer{.gap = 2, .align = plum::LayoutAlign::Stretch},
                                       plum::ReorderableChildren{.kind = "row"});
for (const char* item : {"First", "Second", "Third"}) {
  plum::makeButton(list, item, {.role = plum::ThemeColor::Surface, .justify = plum::LayoutJustify::Start});
}
list.observe<plum::Reordered>([status](plum::Reordered&) {
  status.ensure<plum::TextVisual>().text = "Reordered";
});
// A grip at the panel's bottom-right corner that resizes it (never below its content).
plum::spawn(panel, plum::ResizeHandle{});
```

<img src="images/recipe-widgets.png" width="324" alt="A slider, a dropdown, a reorderable list and a resize grip">
<!-- /guide-example -->

### A text field

<!-- guide-example: recipe-text-field -->
```cpp
const flecs::entity panel = plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .gap = 8});
const flecs::entity greeting = plum::makeLabel(panel, "What is your name?");
const flecs::entity name =
    plum::spawn(panel, plum::TextField{.placeholder = "your name"});
// The observer gets the field itself as `self`; only the greeting is captured.
name.observe<plum::TextSubmitted>([greeting](flecs::entity self) {  // Enter
  greeting.ensure<plum::TextVisual>().text = "Hello, " + self.get<plum::TextField>().text + "!";
});
// Multi-line: .multiline = true, .rows = 4
```

<img src="images/recipe-text-field.png" width="324" alt="A text field that greets on Enter">
<!-- /guide-example -->

### Code to select and copy

<!-- guide-example: recipe-code -->
```cpp
const flecs::entity panel = plum::makeWindow(root, {.title = "Code to copy"});
plum::spawn(panel, plum::TextField{
                       .text = "int main() {\n  return 0;  // done\n}",
                       .fontPath = "fonts/JetBrainsMonoNL-Regular.ttf",
                       .multiline = true,
                       .readOnly = true,
    // Bytes of the text, [begin, end): two keywords and the comment.
                       .spans = {{.begin = 0, .end = 3, .role = plum::ThemeColor::Accent},
                                 {.begin = 15, .end = 21, .role = plum::ThemeColor::Accent},
                                 {.begin = 26, .end = 33, .role = plum::ThemeColor::TextDim}}});
```

<img src="images/recipe-code.png" width="282" alt="Colored code in a read-only text field">
<!-- /guide-example -->

### A long list

Only the rows in view exist; see [`ListView`](#listview).

<!-- guide-example: recipe-long-list -->
```cpp
// 10000 items; only the rows in view exist.
const plum::State<std::vector<Message>> messages;
messages.mutate([](std::vector<Message>& v) {
  for (int i = 1; i <= 10000; ++i) {
    v.push_back({i, "Message " + std::to_string(i)});
  }
});
const plum::State<plum::ItemSelection> selection{{.mode = plum::SelectionMode::Multiple}};

const flecs::entity window =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .title = "Messages"});
const flecs::entity list = plum::spawn(
    window,
    plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .align = plum::LayoutAlign::Stretch},
    plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(140)},
    plum::ScrollContainer{});
const auto makeRow = [](flecs::entity rows, const plum::State<Message>& message) {
  const flecs::entity row = plum::spawn(rows, plum::LayoutContainer{.padding = {8, 4, 8, 4}});
  plum::bindText(plum::makeLabel(row, ""), [message] { return message.get().subject; });
  return row;
};
// The same as bindEach, with rows for what is in view.
plum::bindList(list, messages, [](const Message& m) { return m.id; }, makeRow);
plum::bind(list, &plum::ListView::selection, selection);

const flecs::entity status = plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim);
plum::bindText(status, [selection] { return std::to_string(selection.get().keys.size()) + " selected"; });
// Enter or a double click; what opening means is the application's.
list.observe<plum::ListActivated>([messages, status](plum::ListActivated& opened) {
  plum::spawn(status.parent(), plum::TextVisual{.text = "Opened " + messages.peek()[opened.index].subject});
});
// Deleting the selected ones: the keyboard goes on from their place.
plum::makeButton(window, "Delete").observe<plum::Click>([messages, selection](plum::Click&) {
  messages.mutate([&](std::vector<Message>& v) {
    std::erase_if(v, [&](const Message& m) { return plum::isSelected(selection.peek(), plum::itemKey(m.id)); });
  });
  selection.mutate([](plum::ItemSelection& s) { s.keys.clear(); });
});
```

<img src="images/recipe-long-list.png" width="324" alt="A list of 10000 messages with a button to delete the selected ones">
<!-- /guide-example -->

### A table

Sorted by the application when the user asks for it; see [`TableView`](#tableview).

<!-- guide-example: recipe-table -->
```cpp
const plum::State<std::vector<Track>> tracks{{{1, "Nocturne", 271}, {2, "Overture", 402}, {3, "Etude", 154}}};

const flecs::entity window =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(300), .title = "Playlist"});
const flecs::entity table = plum::spawn(
    window,
    plum::TableView{.columns = {{.title = "Title", .sortable = true},
                                {.title = "Seconds",
                                 .width = plum::SizeRule::fixed(90),
                                 .sortable = true,
                                 .align = plum::LayoutJustify::End}},
                    .selection = {.mode = plum::SelectionMode::Single}},
    plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(130)},
    plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Control),
    plum::Persist{"playlist"});  // the widths the user gives the columns
// One function per column. One that takes (cell, item) can put any widget into the cell.
plum::bindTable(table, tracks, &Track::id, &Track::title,
                [](const Track& t) { return std::to_string(t.seconds); });

// The table only asks: sorting is the application's, and so is what the header shows.
table.observe<plum::TableSortRequested>([tracks](flecs::entity self, plum::TableSortRequested& request) {
  tracks.mutate([&](std::vector<Track>& all) {
    if (request.sort.column == 0) {
      std::ranges::stable_sort(all, {}, &Track::title);
    } else {
      std::ranges::stable_sort(all, {}, &Track::seconds);
    }
    if (request.sort.descending) {
      std::ranges::reverse(all);
    }
  });
  self.ensure<plum::TableView>().sort = request.sort;
  self.modified<plum::TableView>();
});
const flecs::entity status = plum::makeLabel(window, "Nothing playing", 0.0F, plum::ThemeColor::TextDim);
// Enter or a double click on a row.
table.observe<plum::ListActivated>([tracks, status](plum::ListActivated& played) {
  status.ensure<plum::TextVisual>().text = "Playing " + tracks.peek()[played.index].title;
});
```

<img src="images/recipe-table.png" width="364" alt="A playlist in a table with sortable columns">
<!-- /guide-example -->

### A scrolling list

<!-- guide-example: recipe-scrolling -->
```cpp
const flecs::entity panel = plum::makeWindow(root, {.width = plum::SizeRule::fixed(200), .title = "50 rows"});
const flecs::entity list =
    plum::spawn(panel,
                plum::LayoutContainer{.gap = 2, .align = plum::LayoutAlign::Stretch},
                plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(120)},
                plum::ScrollContainer{});
for (int i = 0; i < 50; ++i) {
  plum::spawn(list, plum::TextVisual{.text = "Row " + std::to_string(i)});
}
```

<img src="images/recipe-scrolling.png" width="264" alt="A list of 50 rows in a scroll container">
<!-- /guide-example -->

### Styled text and links

<!-- guide-example: recipe-links -->
```cpp
const flecs::entity panel = plum::makeWindow(root, {.title = "Styled text and links"});
// Spans are bytes of the text, [begin, end).
plum::spawn(panel, plum::TextVisual{
                       .text = "Save writes the file. Read the manual or see the shortcuts.",
                       .size = 16,
                       .spans = {{.begin = 0, .end = 4, .role = plum::ThemeColor::Danger},
                                 plum::linkSpan(31, 37, "https://example.com/manual"),
                                 plum::linkSpan(45, 58, "app:shortcuts")}});
const flecs::entity status = plum::makeLabel(panel, "No link used yet");
// The program's own links: taken here. The others open in the browser.
panel.observe<plum::LinkOpened>([status](plum::LinkOpened& link) {
  if (link.url == "app:shortcuts") {
    link.handled = true;
    status.ensure<plum::TextVisual>().text = "Ctrl+S saves";
  }
});
```

<img src="images/recipe-links.png" width="524" alt="A text with a colored word and two links">
<!-- /guide-example -->

### Fonts in the scene

<!-- guide-example: recipe-fonts -->
```cpp
const flecs::entity panel = plum::makeWindow(root, {.title = "Fonts"});
// Uses the default font from registerFontAssets():
plum::spawn(panel, plum::TextVisual{.text = "Inter, the default font", .size = 20});
// A specific font by path (loaded once, shared, released with the last entity using it):
plum::spawn(panel, plum::TextVisual{.fontPath = "fonts/NotoSansHebrew-Regular.ttf", .text = "שלום", .size = 28});
```

<img src="images/recipe-fonts.png" width="282" alt="The default font and a font by path">
<!-- /guide-example -->

### An image by path

<!-- guide-example: recipe-images -->
```cpp
const flecs::entity panel = plum::makeWindow(root, {.title = "Images by path"});
const flecs::entity row = plum::spawn(panel,
                                      plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 12});
plum::spawn(row, plum::ImageVisual{.path = "images/icon-128.png", .size = {48, 48}});
// A missing file shows a magenta/black checkerboard (and logs an error).
plum::spawn(row, plum::ImageVisual{.path = "images/missing.png", .size = {48, 48}});
// Without a size: its own, 48 x 48 logical pixels. On a fine screen density@2x.png is drawn,
// which has 96 x 96.
plum::spawn(row, plum::ImageVisual{.path = "images/density.png"});
// Radii of half its size make a square image a circle.
plum::spawn(row, plum::ImageVisual{.path = "images/portrait.png", .size = {48, 48}, .cornerRadii = plum::CornerRadii{24}});
// A frame of any size from one small image: its borders (left, top, right, bottom, 11 pixels
// here) keep their size, the middle stretches.
const flecs::entity frame = plum::spawn(panel,
                                        plum::LayoutContainer{.padding = {16, 16, 16, 16}},
                                        plum::ImageVisual{.path = "images/frame.png", .slices = {11, 11, 11, 11}});
// Images draw over text of the same z, so the text goes in front.
plum::spawn(frame, plum::TextVisual{.text = "Engine room", .size = 16.0F}, plum::DrawOrder{.z = 1});
// A patterned one: its diamonds and dots repeat instead, in whole copies.
const flecs::entity quilt = plum::spawn(panel,
                                        plum::LayoutContainer{.padding = {20, 14, 20, 14}},
                                        plum::ImageVisual{.path = "images/quilt.png", .slices = {8, 8, 8, 8}, .repeatX = plum::ImageRepeat::Round, .repeatY = plum::ImageRepeat::Round});
plum::spawn(quilt, plum::TextVisual{.text = "Sewing room", .size = 16.0F}, plum::DrawOrder{.z = 1});
```

<img src="images/recipe-images.png" width="312" alt="Images by path, the missing-image placeholder and two frames of nine slices">
<!-- /guide-example -->

### A shader of your own

The shader, `shaders/charge.sc`:

```glsl
// A bar filled up to p0.x (0 to 1) with p1, over the element's color. p0.y: how bright the
// light is that runs along the filled part every two seconds.
#define MATERIAL_USES_TIME

vec4 material(Element element)
{
	float end = element.size.x * element.p0.x;
	float filled = clamp((end - element.position.x) / element.pixel + 0.5, 0.0, 1.0);
	float away = element.position.x / max(end, 1.0) - fract(element.time / 2.0) * 1.4 + 0.2;
	vec4 fill = element.p1;
	fill.rgb += element.p0.y * exp(-40.0 * away * away);
	return mix(element.color, fill, filled);
}
```

It is compiled in with `plum_add_shaders(my_app shaders)` and registered with
`registerMaterials(world, renderer, my_app_shaders())`
([Materials](#materials-shaders-of-your-own)). Then entities name it:

<!-- guide-example: recipe-materials -->
```cpp
const flecs::entity panel = plum::makeWindow(root, {.width = plum::SizeRule::fixed(220), .title = "Batteries"});
// Both bars have the same shader, and with it one draw call; their parameters differ.
const auto bar = [&](float charge, float light, glm::vec4 color) {
  return plum::spawn(panel,
                     plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(16)},
                     plum::MaterialVisual{.material = "charge", .p0 = {charge, light, 0, 0}, .p1 = color},
                     plum::Themed{.box = plum::ThemeColor::Field, .radius = plum::ThemeRadius::Round});
};
bar(0.3F, 0, {0.85F, 0.35F, 0.3F, 1});
const flecs::entity charging = bar(0.7F, 0.5F, {0.25F, 0.7F, 0.45F, 1});
// A changed parameter shows with the next frame.
plum::makeButton(panel, "Charge").observe<plum::Click>([charging](plum::Click&) {
  plum::MaterialVisual& material = charging.ensure<plum::MaterialVisual>();
  material.p0.x = std::min(material.p0.x + 0.1F, 1.0F);
  charging.modified<plum::MaterialVisual>();
});
```

<img src="images/recipe-materials.png" width="284" alt="Two battery bars drawn by a shader">
<!-- /guide-example -->

### Curves and chains

Paths draw in their entity's coordinates; `PathVisual` fills and strokes one,
`ChainVisual` places images along it and `PathImageVisual` bends an image along it (see
[Paths](#drawing-without-the-ecs) for `Path`, `Stroke` and the placement options).

<!-- guide-example: recipe-paths -->
```cpp
const flecs::entity panel = plum::makeWindow(root, {.title = "Curves and chains"});
// A canvas: paths draw in its coordinates, from its top-left corner.
const flecs::entity canvas = plum::spawn(panel,
                                         plum::LayoutItem{plum::SizeRule::fixed(300), plum::SizeRule::fixed(130)});
// A layer of the canvas, not laid out (Floating), with the given path visuals.
const auto layer = [&](auto&&... visuals) { return plum::spawn(canvas, plum::Floating{}, visuals...); };
const std::vector<glm::vec2> wave{{10, 110}, {40, 10}, {90, 120}, {130, 20}, {150, 70}};

plum::Path spline;
spline.bspline(wave);  // cubic, through the first and last point
layer(plum::PathVisual{.path = spline,
                       .stroke = plum::Stroke{.cap = plum::LineCap::Round,
                                              .colors = {{0, {0.36F, 0.42F, 0.95F, 1}}, {1, {0.95F, 0.4F, 0.5F, 1}}},
                                              .widths = {{0, 2}, {0.5F, 12}, {1, 2}}}});
plum::Path blob;
blob.bspline(std::vector<glm::vec2>{{175, 20}, {230, 5}, {260, 50}, {215, 70}, {180, 60}}, 3, true);
layer(plum::PathVisual{.path = blob, .fill = glm::vec4{0.36F, 0.42F, 0.95F, 0.4F},
                       .stroke = plum::Stroke{.width = 2, .color = {0.36F, 0.42F, 0.95F, 1}}});
// A chain: links on the chords of a curve, every other one edge-on.
plum::Path hanging;
hanging.moveTo({170, 78}).quadTo({230, 112}, {290, 78});
layer(plum::PathVisual{.path = hanging},
      plum::ChainVisual{.imagePath = "images/chain-link.png", .alternatePath = "images/chain-link-edge.png",
                        .size = {16, 8}, .along = {.spacing = 11, .chord = true}});
// A rope: an image bent along a curve, repeating at its own aspect ratio.
plum::Path rope;
rope.moveTo({175, 118}).cubicTo({215, 104}, {250, 134}, {295, 116});
layer(plum::PathVisual{.path = rope}, plum::PathImageVisual{.imagePath = "images/rope.png", .width = 10});
```

<img src="images/recipe-paths.png" width="384" alt="A tapered B-spline, a filled closed spline, a chain and a rope">
<!-- /guide-example -->

### Snapping: wires between sockets

Snap points (see [`SnapPoint`](#snappoint)) pull dragged items onto them: here the ends of a
wire snap onto the sockets of two nodes, and a node dragged away carries the ends snapped
to it. The wire is a [`PathThrough`](#paththrough) its two ends, so it follows them however
they move.

<!-- guide-example: recipe-snapping -->
```cpp
const flecs::entity panel = plum::makeWindow(root, {.title = "Wire the sockets"});
// A canvas that clips what it holds: nodes and wire ends are all its children.
const flecs::entity canvas = plum::spawn(panel,
                                         plum::LayoutItem{plum::SizeRule::fixed(260), plum::SizeRule::fixed(110)},
                                         plum::BoxVisual{.color = {0.1F, 0.11F, 0.14F, 1}},
                                         plum::ClipsChildren{});
// A node: a draggable box with a socket, a SnapPoint that takes "wire" ends.
const auto node = [&](glm::vec2 at, float socketX) {
  const flecs::entity box = plum::spawn(
      canvas,
      plum::floatingAt(at),
      plum::BoxVisual{.size = {60, 36}, .color = {0.25F, 0.27F, 0.35F, 1}, .pivot = {0, 0},
                      .cornerRadii = glm::vec4{6}},
      plum::Draggable{});
  return plum::spawn(box,
                     plum::Transform2D{.position = {socketX, 18}},
                     plum::BoxVisual{.size = {10, 10}, .color = {0.7F, 0.72F, 0.8F, 1}, .cornerRadii = glm::vec4{5}},
                     plum::SnapPoint{.accepts = "wire", .radius = 14});
};
const flecs::entity out = node({12, 16}, 60);
node({180, 58}, 0);
// The wire's ends: dots that snap onto sockets by their centre. They stay children of
// the canvas (never of a node), so no node's clipping cuts them.
const auto end = [&](glm::vec2 at) {
  return plum::spawn(canvas,
                     plum::floatingAt(at),
                     plum::BoxVisual{.size = {8, 8}, .color = {0.36F, 0.42F, 0.95F, 1}, .cornerRadii = glm::vec4{4}},
                     plum::Draggable{.dropKind = "wire"});
};
const flecs::entity a = end({0, 0}).add<plum::SnappedTo>(out);  // starts on a socket
const flecs::entity b = end({140, 92});                          // drag it onto the other
// The wire runs through its ends: rebuilt whenever one moves (dragged, or carried along
// by the node it is snapped to).
plum::spawn(
    canvas,
    plum::Floating{},
    plum::PathThrough{.points = {a, b}, .build = [](std::span<const glm::vec2> p) {
                        plum::Path path;
                        path.moveTo(p[0]).cubicTo(p[0] + glm::vec2{40, 0}, p[1] - glm::vec2{40, 0}, p[1]);
                        return plum::PathVisual{
                            .path = path, .stroke = plum::Stroke{.width = 2.5F, .color = {0.36F, 0.42F, 0.95F, 1}}};
                      }});
```

<img src="images/recipe-snapping.png" width="344" alt="A wire whose ends snap onto the sockets of two nodes">
<!-- /guide-example -->

### A window with a live label

<!-- guide-example: recipe-live-label -->
```cpp
const flecs::entity window =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(220), .layer = 2, .title = "Status"});
plum::makeLabel(window, "Everything is fine");
// The label's update lives with it: updateAnimations() runs it every frame.
const flecs::entity uptime = plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim);
uptime.set<plum::Animated>({[](flecs::entity e, const plum::AnimationTime& time) {
  e.ensure<plum::TextVisual>().text = "up " + std::to_string(static_cast<int>(time.seconds)) + " s";
}});
plum::makeButton(window, "Close").observe<plum::Click>([window](plum::Click&) {
  window.add<plum::Hidden>();
});
```

<img src="images/recipe-live-label.png" width="284" alt="A window with a live label and a close button">
<!-- /guide-example -->

The window is a layout root of its own, which `UiSystem::update` lays out like the panel
above.

### Animating values

The handler sets plain values; the animations show the way there. The fill follows its
width with a spring (a click while it moves adds to where it is heading:
`animationTarget`), its color fades with a transition, and the square turns until the bar
is full.

<!-- guide-example: recipe-animation -->
```cpp
const flecs::entity window =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(224), .gap = 8, .title = "Download"});
const flecs::entity row = plum::spawn(window, plum::rowLayout());
const flecs::entity more = plum::makeButton(row, "More");
// A busy square turning at a constant rate. Animated entities are Floating: layout does
// not place them, so what the animation writes stays.
const flecs::entity holder = plum::spawn(row, plum::LayoutItem{plum::SizeRule::fixed(16), plum::SizeRule::fixed(16)});
const flecs::entity spinner = plum::spawn(holder,
                                          plum::Floating{},
                                          plum::Transform2D{.position = {8, 8}, .rotation = 0.4F},
                                          plum::BoxVisual{.size = {10, 10}, .color = {0.4F, 0.6F, 1, 1}});
plum::animate(spinner, plum::spin(4.0F));
// A bar whose fill follows its width with a spring and fades to its new color.
const flecs::entity track = plum::spawn(
    window,
    plum::LayoutItem{plum::SizeRule::fixed(200), plum::SizeRule::fixed(8)},
    plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Round));
const flecs::entity fill = plum::spawn(track,
                                       plum::Floating{},
                                       plum::Transform2D{},
                                       plum::BoxVisual{.size = {50, 8}, .color = {0.4F, 0.6F, 1, 1}, .pivot = {0, 0}},
                                       plum::Themed{.radius = plum::ThemeRadius::Round});
const plum::AnimatedField size = plum::field(&plum::BoxVisual::size);
plum::animate(fill, plum::Spring{.field = size});
plum::animate(fill, plum::Transition{.field = plum::field(&plum::BoxVisual::color), .seconds = 0.5F});
// The handler only sets the new values; the animations show the way there.
more.observe<plum::Click>([fill, size, spinner](plum::Click&) {
  // Where the width is heading, not where it is on the way.
  const float width = std::min(plum::animationTarget(fill, size)->x + 50.0F, 200.0F);
  plum::BoxVisual& box = fill.ensure<plum::BoxVisual>();
  box.size.x = width;
  if (width == 200.0F) {
    box.color = {0.3F, 0.8F, 0.4F, 1};
    plum::stopAnimations(spinner);
  }
  fill.modified<plum::BoxVisual>();
});
```

<img src="images/recipe-animation.png" width="288" alt="A window with a spinning square and a progress bar">
<!-- /guide-example -->

Motion through more than two values is a `Keyframes`. Layout does not write rotations, but it places an
entity by its top-left corner, around which it would turn; the picture is `Floating` in a holder of its size to
turn around its middle.

<!-- guide-example: recipe-keyframes -->
```cpp
const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(200), .title = "Doorbell"});
const flecs::entity row = plum::spawn(window, plum::rowLayout());
const flecs::entity holder = plum::spawn(row, plum::LayoutItem{plum::SizeRule::fixed(40), plum::SizeRule::fixed(40)});
const flecs::entity picture = plum::spawn(holder,
                                          plum::floatingAt({20, 20}),
                                          plum::ImageVisual{.path = "images/portrait.png", .size = {40, 40}, .cornerRadii = plum::CornerRadii{20}});
plum::makeButton(row, "Ring").observe<plum::Click>([picture](plum::Click&) {
  // To both sides, less each time, and back to rest. Without a frame at 0 it starts from where
  // the picture is: a click while it still swings does not make it jump.
  plum::animate(picture, plum::Keyframes{.field = plum::field(&plum::Transform2D::rotation),
                                         .frames = {{.at = 0.15F, .value = 0.5F},
                                                    {.at = 0.4F, .value = -0.4F},
                                                    {.at = 0.6F, .value = 0.25F},
                                                    {.at = 0.8F, .value = -0.1F},
                                                    {.at = 1.0F, .value = 0.0F}},
                                         .seconds = 0.8F});
});
```

<img src="images/recipe-keyframes.png" width="264" alt="A round picture and a button that lets it swing">
<!-- /guide-example -->

### A modal dialog

A `Modal` window blocks input to everything behind it until the application closes it.
Escape and outside clicks close nothing unless its flags say so, and then they only emit
`CloseRequested`; the application's own close action decides.

<!-- guide-example: recipe-modal -->
```cpp
const flecs::entity note = plum::makeWindow(root, {.width = plum::SizeRule::fixed(300), .title = "Note"});
const flecs::entity status = plum::makeLabel(note, "Unsaved changes");
plum::spawn(note, plum::TextField{.placeholder = "Blocked while the dialog is open"});

// A decision the user has to make: nothing behind the dialog takes input until it closes.
const flecs::entity dialog = plum::makeWindow(
    root, {.position = {40, 50}, .width = plum::SizeRule::fixed(280), .border = true});
// Escape asks to close; outside clicks do not. Everything behind it is dimmed.
dialog.set<plum::Modal>({.closeOnEscape = true, .dim = 0.35F});
plum::makeLabel(dialog, "Discard changes?", 17.0F);
plum::makeLabel(dialog, "Your edits to this note will be lost.", 0.0F, plum::ThemeColor::TextDim);
const flecs::entity buttons = plum::spawn(
    dialog,
    plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8, .justify = plum::LayoutJustify::End});
// The close action is the application's: both buttons and Escape remove the dialog.
// After the events: deleting the window of the button being clicked must wait until the
// click has been delivered (see afterEvents).
const auto close = [status](flecs::entity window, const char* outcome) {
  status.ensure<plum::TextVisual>().text = outcome;
  plum::afterEvents(window.world(), [window] { window.destruct(); });
};
plum::makeButton(buttons, "Keep editing").observe<plum::Click>([dialog, close](plum::Click&) {
  close(dialog, "Still editing");
});
plum::makeButton(buttons, "Discard", {.role = plum::ThemeColor::Danger})
    .observe<plum::Click>([dialog, close](plum::Click&) { close(dialog, "Discarded"); });
dialog.observe<plum::CloseRequested>([dialog, close](plum::CloseRequested&) {
  close(dialog, "Still editing");
});
```

<img src="images/recipe-modal.png" width="384" alt="A modal dialog over a status label">
<!-- /guide-example -->

While the dialog is open, the note's text field cannot be clicked or focused, Tab moves
between the two buttons only, and keys do not reach shortcuts on the root.

### Settings kept in States

One value, several views: the checkbox, the slider's visibility and the status line all
follow `sound`, whether the user clicks the checkbox or code (the Mute button) sets it.
See [State and bindings](#state-and-bindings).

<!-- guide-example: recipe-bindings -->
```cpp
// The application's state: plain values the UI follows (copies share one value).
const plum::State<bool> sound{true};
const plum::State<float> volume{0.6F};

const flecs::entity window =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(240), .title = "Audio"});
// Two-way: the widgets show the States, and what the user changes is written back.
const flecs::entity enabled = plum::spawn(window, plum::Checkbox{.label = "Sound"});
plum::bind(enabled, &plum::Checkbox::checked, sound);
const flecs::entity slider = plum::spawn(window,
                                         plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fixed(6)},
                                         plum::Slider{});
plum::bind(slider, &plum::Slider::value, volume);
// Computed: they run again whenever a State they read changes.
plum::bindShown(slider, [sound] { return sound.get(); });
const flecs::entity status = plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim);
plum::bindText(status, [sound, volume] {
  return sound.get() ? "Volume " + std::to_string(static_cast<int>(std::lround(volume.get() * 100))) + " %"
                     : std::string{"Muted"};
});
// Code changes only the State; the checkbox, the slider and the label follow in this frame.
plum::makeButton(window, "Mute").observe<plum::Click>([sound](plum::Click&) { sound.set(false); });
```

<img src="images/recipe-bindings.png" width="304" alt="Audio settings kept in States">
<!-- /guide-example -->

### Opening and saving files

The system's own dialogs (`IFileDialogs`, see [File dialogs](#file-dialogs)):

<!-- guide-example: recipe-file-dialogs -->
```cpp
// `dialogs`: the program's plum::IFileDialogs*, connected with ui.setFileDialogs(dialogs).
const flecs::entity window = plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .title = "Note"});
const plum::State<std::string> status{"Not saved"};
plum::bindText(plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim), [status] { return status.get(); });
const flecs::entity buttons = plum::spawn(
    window, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 6});

plum::makeButton(buttons, "Open...").observe<plum::Click>([status](plum::Click&) {
  dialogs->open({.title = "Open a note", .filters = {{"Notes", {"txt", "md"}}, {"All files", {}}}},
                // Later, at the start of a frame. Nothing chosen: nothing to do.
                [status](const plum::FileDialogResult& result) {
                  if (result.chosen()) {
                    status.set("Opened " + plum::pathText(result.paths.front().filename()));
                  }
                });
});
plum::makeButton(buttons, "Save...").observe<plum::Click>([status](plum::Click&) {
  dialogs->save({.filters = {{"Notes", {"txt"}}}, .suggestedName = "note.txt"},
                [status](const plum::FileDialogResult& result) {
                  if (result.outcome == plum::FileDialogOutcome::Unavailable) {
                    status.set("Cannot ask for a file: " + result.message);
                  } else if (result.chosen()) {
                    // Written before this returns: a browser downloads the file then.
                    std::FILE* file = plum::openFile(result.paths.front(), "wb");
                    const bool saved = file != nullptr && std::fputs("Dear diary\n", file) >= 0;
                    const bool closed = file != nullptr && std::fclose(file) == 0;
                    status.set(saved && closed ? "Saved" : "Could not save");
                  }
                });
});
```

<img src="images/recipe-file-dialogs.png" width="324" alt="A note's window with buttons to open and save a file">
<!-- /guide-example -->

### A menu bar

One description, in the system's menu bar on a Mac and in the window elsewhere (see
[`MenuBar`](#menubar)):

<!-- guide-example: recipe-menu-bar -->
```cpp
const flecs::entity window =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(360), .align = plum::LayoutAlign::Stretch});
// On a Mac the menus are in the system's menu bar and this row is hidden
// (ui.setSystemMenu(...), see "Setting up an application"); elsewhere it is the menu bar.
const flecs::entity bar = plum::spawn(
    window,
    plum::MenuBar{.menus = {{.label = "File",
                             .submenu = {{.label = "New", .shortcut = {.key = plum::Key::N}, .id = "file.new"},
                                         {.separator = true},
                                         {.label = "Quit", .role = plum::MenuRole::Quit}}},
                            plum::editMenu(),  // for the text field with the focus
                            {.label = "View",
                             .submenu = {{.label = "Word count",
                                          .checked = true,
                                          .shortcut = {.key = plum::Key::L, .shift = true},
                                          .id = "view.count"}}}}});
const flecs::entity text = plum::spawn(window, plum::TextField{.multiline = true, .rows = 4});
const flecs::entity count = plum::makeLabel(window, "Word count: 0", 0.0F, plum::ThemeColor::TextDim);

// Clicks, keys and shortcuts, in either menu bar, arrive here.
bar.observe<plum::MenuChosen>([text, count](flecs::entity self, plum::MenuChosen& chosen) {
  if (chosen.id == "file.new") {
    text.ensure<plum::TextField>().text = "";
    text.modified<plum::TextField>();
  } else if (chosen.id == "view.count") {
    plum::MenuItem& item = *plum::findMenuItem(self.ensure<plum::MenuBar>().menus, "view.count");
    item.checked = !item.checked;  // the check mark follows
    self.modified<plum::MenuBar>();
    if (item.checked) {
      count.remove<plum::Hidden>();
    } else {
      count.add<plum::Hidden>();
    }
  }  // Quit closes the window by itself (set chosen.handled to do something else)
});
```

<img src="images/recipe-menu-bar.png" width="424" alt="A text window with a menu bar">
<!-- /guide-example -->

### A list kept in a State

The rows follow the list by key: adding an item makes one row, checking an item off
changes only its row, and sorting moves the rows instead of rebuilding them. With the
[`LayoutTransition`](#layouttransition) the rows below a removed one move up instead of jumping. See
[Lists: `bindEach`](#lists-bindeach).

<!-- guide-example: recipe-list -->
```cpp
// The list is application state; every row follows its item by key (`id`).
const plum::State<std::vector<Errand>> errands{std::vector<Errand>{
    {1, "Buy milk"}, {2, "Post the letter", true}, {3, "Call the plumber"}}};
const plum::State<int> nextId{4};

const flecs::entity window =
    plum::makeWindow(root, {.width = plum::SizeRule::fixed(260), .title = "Errands"});
const flecs::entity field = plum::spawn(window, plum::TextField{.placeholder = "New errand"});
field.observe<plum::TextSubmitted>([field, errands, nextId] {
  const int id = nextId.peek();
  nextId.set(id + 1);
  errands.mutate([&](std::vector<Errand>& v) { v.push_back({id, field.get<plum::TextField>().text}); });
  field.ensure<plum::TextField>().text = "";
  field.modified<plum::TextField>();
});

const flecs::entity list = plum::spawn(
    window,
    plum::LayoutContainer{.direction = plum::LayoutDirection::Column, .gap = 2, .align = plum::LayoutAlign::Stretch},
    plum::FocusMovesToNextRow{},  // a removed row's focus goes to the next one
    plum::LayoutTransition{});    // and the rows below it move up
plum::bindEach(list, errands, [](const Errand& e) { return e.id; }, [errands](flecs::entity rows, const plum::State<Errand>& errand) {
  const flecs::entity row = plum::spawn(rows, plum::rowLayout(6));
  const flecs::entity check = plum::spawn(row,
                                          plum::Checkbox{},
                                          plum::LayoutItem{plum::SizeRule::grow(), plum::SizeRule::fit()});
  // The row shows its item...
  plum::bindWith<plum::Checkbox>(check, [errand](plum::Checkbox& c) {
    c.checked = errand.get().done;
    c.label = errand.get().title;
  });
  // ...and changes it: the change is written into the list.
  check.observe<plum::Toggled>([errand](plum::Toggled& t) {
    errand.mutate([&](Errand& e) { e.done = t.on; });
  });
  // Removing the item removes its row (after the events, so this click is safe).
  plum::makeButton(row, "\u00d7", {.padding = {6, 0, 6, 0}}).observe<plum::Click>([errands, errand](plum::Click&) {
    errands.mutate([id = errand.peek().id](std::vector<Errand>& v) {
      std::erase_if(v, [id](const Errand& e) { return e.id == id; });
    });
  });
  return row; });

const flecs::entity left = plum::makeLabel(window, "", 0.0F, plum::ThemeColor::TextDim);
plum::bindText(left, [errands] {
  return std::to_string(std::ranges::count(errands.get(), false, &Errand::done)) + " left";
});
```

<img src="images/recipe-list.png" width="324" alt="Errands kept in a State, one row per item">
<!-- /guide-example -->

## Drawing without the ECS

`IRenderer` can be used directly between `beginFrame` and `endFrame` (inside the
`Application::run` callback):

```cpp
renderer.drawBox({.center = {200, 100}, .size = {120, 40}, .color = {1, 0, 0, 0.5F}});
renderer.drawText({.font = font.id(), .utf8 = "Hello", .position = {150, 105}, .size = 20});
renderer.drawImage({.image = icon.id(), .center = {300, 100}, .size = {48, 48}});
```

`Box::cornerColors` (top-left, top-right, bottom-right, bottom-left) draws gradients.
`Box::cornerRadii` (same order) rounds corners; `borderWidth` + `borderColor` add a border
inside the edge (fill alpha 0 for an outline only); `blur` (a CSS blur radius) softens
the edges for shadows. `roundedBoxDistance` / `fitCornerRadii`
(`render/box.hpp`) give the shape on the CPU, for hit tests.
Each draw takes `layer`, `stack` (sorts between layer and z: everything with a lower stack
draws first; the ECS uses it for stacking contexts), `z`, a `transform` (`glm::mat3`, see `affine2d.hpp`:
`affine2D`, `rotationAround`; `decomposeAffine2D` gives back translation, rotation and scale, `minScale` and `maxScale` the least and most it stretches any direction), an optional `clip` rectangle (window pixels) and an optional
`clipId`: a clip registered for this frame with `addClip(Clip{rect, shape, parent})`
(`render/clip_rect.hpp`). A `Clip` keeps the pixels inside its `rect`, inside its
`shape` if it has one (`ClipShape{toLocal, halfSize, radii}`: a rectangle in its own
coordinates, rotated, scaled or rounded; `toLocal` maps window pixels to coordinates
centered on it) and inside its `parent` clip, so nested clips are chains; equal clips get
the same id, and ids are valid until the next `beginFrame()`. The shaders cut every pixel
against the whole chain (up to 8 levels), antialiased at fractional edges (pixel-aligned
edges stay hard), so draws with different clips still share a draw call.
`insideClipShape(shape, point)` (`render/box.hpp`) is the shape test on the CPU.

```cpp
// A list with rounded corners inside a turned card: rows drawn in it are cut by both.
plum::ClipShape card{.toLocal = glm::inverse(plum::affine2D({300, 200}, 0.2F, glm::vec2{1})),
                       .halfSize = {150, 100}, .radii = glm::vec4{12}};
const plum::ClipId cardClip = renderer.addClip(
    {.rect = plum::transformedBounds(glm::inverse(card.toLocal), -card.halfSize, card.halfSize), .shape = card});
const plum::ClipId listClip = renderer.addClip({.rect = {{200, 150}, {420, 260}}, .parent = cardClip});
renderer.drawBox({.center = {300, 160}, .size = {260, 30}, .color = {1, 1, 1, 1}, .clipId = listClip});
```
`requestScreenshot(done)` captures the next frame; `done` gets its pixels (`Screenshot`:
RGBA8, physical pixels, top row first) a frame or two later. `viewportSize()` is the
drawable area in logical pixels. When a font gains glyphs,
only its new texture rows are uploaded (`stats().fontUploadBytes`). `stats()` reports the last
frame's draw calls, quads (stroke pieces included) and atlas pages. Quads entirely outside their `clip` are dropped
(they would draw nothing) and do not count.

**Paths** (`render/path.hpp`, `render/stroke.hpp`). A `Path` holds curves in logical
pixels: `moveTo`, `lineTo`, `quadTo`, `cubicTo`, `close`, and shapes as closed subpaths
(`addCircle`, `addRoundedRect`). `bspline(points, degree, closed)` adds a B-spline (degree 1
to 3) converted exactly to Bezier segments: open splines are clamped (they start at the
first control point and end at the last), closed ones periodic (a smooth loop). Draw it
with `drawPath(PathDraw{&path, fill, stroke, transform, layer, z, stack, clip, clipId})`;
the path is read during the call only, so it can be a local. `fill` (a straight RGBA
color) fills the inside with the nonzero rule (a contour wound the other way cuts a hole;
open subpaths are closed with a line), antialiased like text; `stroke` draws the outline
over the fill. Fills of the same shape share their data wherever and however large they
are drawn; a shape that changes every frame builds new data each frame, and data no fill
drew in the last frame is dropped once it is most of it.

```cpp
plum::Path wave;
wave.bspline(std::vector<glm::vec2>{{20, 80}, {60, 10}, {100, 120}, {140, 30}, {180, 90}});
renderer.drawPath({.path = &wave,
                   .stroke = plum::Stroke{.width = 6, .color = {0.2F, 0.6F, 1, 0.8F},
                                            .cap = plum::LineCap::Round}});
plum::Path blob;
blob.bspline(std::vector<glm::vec2>{{40, 40}, {120, 20}, {160, 90}, {70, 130}}, 3, true);
renderer.drawPath({.path = &blob, .fill = glm::vec4{1, 0.8F, 0.2F, 1},
                   .stroke = plum::Stroke{.width = 2, .color = {0, 0, 0, 1}}});
```

`Stroke` fields: `width` (path units), `color` (straight RGBA), `cap` (`Butt`, `Round`,
`Square`: the open ends and the ends of dashes), `join` (`Miter`, `Round`, `Bevel`: corners,
where segments meet at an angle) and `miterLimit` (miters longer than limit × width / 2
are beveled, as in SVG), `dashes` (dash, gap, dash, gap: up to four lengths along the path,
an odd count repeats; a zero dash with round caps draws dots) and `dashOffset` (shifts the
pattern; animate it for marching ants), `colors` (`ColorStop{offset, color}`) and
`widths` (`WidthStop{offset, width}`): gradients and tapering along each subpath, offset 0
at its start and 1 at its end. Every pixel of a stroke is covered once, so half
transparent strokes stay even at corners and along curves; where a path crosses itself
the crossing parts do blend over each other. For walking along a path yourself,
`flattenPath(path)` gives each subpath as quadratic pieces with their arc lengths and
`samplePath(subpath, distance)` the point and unit tangent at a distance along it.
`hitsPath(path, fill, &stroke, point, grabWidth, transform)` tells whether a point (path
units) is on the fill or the stroke; `grabWidth` is the least width of the stroke in window
pixels (what `transform` maps to), for the pointer.

**Chains along a path** (`render/path_chain.hpp`). `placeAlongPath(path, AlongPath{spacing,
offset, fitClosed, chord})` returns a `PathPlacement{position, direction, rotation,
distance, subpath, index}` every `spacing` along each subpath; draw anything there with
`rotation` (beads, arrows, the ties of a track). With `chord = true` each item spans to
the next one and sits on the chord between them, turned along it: links that touch, like
a chain. Closed subpaths fit a whole number of items (`fitClosed`). Animate `offset` to
move them along; `index` stays with an item as it moves, so alternating looks (every
other link turned edge-on) move with the chain.

```cpp
for (const plum::PathPlacement& link :
     plum::placeAlongPath(track, {.spacing = 18, .offset = time * 40, .chord = true})) {
  renderer.drawImage({.image = link.index % 2 == 0 ? linkFace : linkEdge, .center = link.position,
                      .size = {22, 12}, .rotation = link.rotation});
}
```

`drawPathImage(PathImage{&path, image, width, repeat, offset, tint, ...})` bends an image
along a path (a rope, a road): its x axis runs along the path, its y axis across it
(`width` path units, its top on the left of the direction of travel). One copy covers
`repeat` units of length before the next starts; 0 keeps the image's aspect ratio,
negative stretches one copy over each subpath; `offset` scrolls it. Corners are mitered
so the strip stays closed; the inside of curves tighter than half the width folds over.
The strip's edges are the image's own edges: give it a transparent row along the top
and bottom for smooth edges.

**Partial redraws** (on by default; `setPartialRedraw(false)` or `PLUM_PARTIAL_REDRAW=0`
turn them off): the frame is kept in an offscreen buffer and copied to the window. Each
frame's quads are compared with the last frame's (`DrawList::footprints()`: a hash of
everything that decides their pixels, and where they can be); only where something
appeared, disappeared, moved or changed is drawn again, as up to 8 disjoint rectangles
(`computeDamage`, in the renderer). A change that an unchanged opaque box drawn after it
covers (an animation behind a window) is not drawn at all. `stats().redrawnFraction` is
the share of the window drawn again, `stats().gpuMilliseconds` the GPU time of a recent
frame; `PLUM_DEBUG_DAMAGE=1` outlines the redrawn areas. A frame whose quads did not
change is skipped entirely: no copy to the window and no GPU frame (`bgfx::frame()`); the
window keeps its content (`stats().presented` is false, `stats().keptFrames` counts them).
It is presented anyway when the window may have lost its content (`IWindow::takeContentLost()`:
the window system asked for a redraw, the window was restored or resized), a screenshot is
pending, or texture uploads or releases wait for a GPU frame. A presented frame reaches
the screen within its own `bgfx::frame()` (the renderer sets `BGFX_RESET_FLIP_AFTER_RENDER`;
bgfx otherwise shows a frame only at the next `bgfx::frame()`, which kept frames skip).

<a id="color-blending"></a>
**Color blending.** Where colors mix (translucent layers, antialiased edges, shadows, scaled
images), the renderer calculates with their sRGB values, as browsers and most toolkits do, or
with the light they stand for. A program chooses when it starts:

```cpp
.install(plum::getRendererComponentWith, plum::ColorBlending::Linear)  // instead of getRendererComponent
```

`PLUM_COLOR_BLENDING=linear` (or `srgb`) overrides that, to compare; `stats().blending` says
what is used. Opaque colors, and gradients between them, look the same either way. `Linear` is
[experimental](#what-stays-compatible). With it:

- Images drawn smaller keep their brightness (a fine black and white pattern turns into the
  gray it looks like from afar, not a darker one), and edges between strong colors have no dark
  fringe.
- Translucent colors come out lighter: half white over black is `#bcbcbc`, not `#808080`. Light
  layers on dark grounds are stronger, dark ones on light grounds weaker, so shadows and the
  dimming behind modals are fainter. Alpha values chosen for `Srgb`, the built-in themes'
  too, may need others.
- Thin dark lines on light grounds look thinner, light ones on dark grounds stronger. Text is
  corrected for that by its color (`linearBlendingWeight()`), on the assumption that dark text
  stands on a light ground and light text on a dark one.
- Colors shown by laying translucent ones over each other differ, which includes the
  `ColorPicker`'s field: away from its upper edge its colors look lighter than the one picked.
- It costs GPU time: on a Mac about 0.5 ms more for a whole 3840x2160 frame that took 2.9 ms.

Colors in `Theme`, images and screenshots stay sRGB values. A GPU without sRGB textures keeps
to `Srgb`, with a warning.

**Several windows.** `addSurface(window)` (a window from `IWindowSystem::createWindow`)
returns a `SurfaceId`; within a frame, `beginSurface(id, size, scale)` sends the following
draws (and `addClip`, `viewportSize`, `contentScale`) to that window until the next
`beginSurface`; `beginFrame` starts with the main window (`kMainSurface`). `endFrame`
draws every window begun in the frame in one GPU frame; a window whose draws did not
change is not drawn into. `removeSurface(id)` before destroying the window.
`requestScreenshot(done, id)` captures one window.

**Drawing into a texture.** `addTextureSurface(size)` returns a `TextureSurface{surface,
image}`: a surface without a window, and the image that shows what was drawn into it.

```cpp
const plum::TextureSurface screen = renderer.addTextureSurface({512, 256});  // pixels
// Each frame:
renderer.drawImage({.image = screen.image, .center = {300, 200}, .size = {256, 128}, .rotation = 0.3F});
renderer.beginSurface(screen.surface, {512, 256}, 2.0F);  // 256 x 128 logical pixels
renderer.drawText({.font = font.id(), .utf8 = "Level 3", .position = {20, 40}, .size = 24});
renderer.beginSurface(plum::kMainSurface, window.framebufferSize(), window.contentScale());
```

It starts transparent. The image has the surface's size in pixels and is drawn like any
other, on any surface but its own, before or after the draws into the texture. Partial
redraws work in it as in a window: draws that did not change, and frames that do not begin
it, cost nothing; when it did change, the places that show it are drawn again in the same
frame. `beginSurface` with another size resizes it; the image's id stays.
`removeSurface(id)` frees both. For a UI in a texture see [UI in a texture](#ui-in-a-texture).

**Textures of your own.** `addExternalImage`, `imageChanged` and `reserveViews`, see
[Your own textures](#your-own-textures-video-cameras-3d-views).

**Materials.** `addMaterial(shader)` makes a [material](#materials-shaders-of-your-own) from a
compiled shader and throws, naming it, when the GPU's driver refuses it; `drawMaterial(MaterialBox{...})`
draws a rectangle with it, placed, rounded and clipped like a `Box`; `removeMaterial(handle)`
frees it after the frame. The time is yours to give (`MaterialBox::time`, seconds; shaders that do
not use it are not drawn again for it).

```cpp
const plum::MaterialHandle wave = renderer.addMaterial(my_app_shaders()[0]);
// Each frame:
renderer.drawMaterial({.material = wave, .center = {200, 100}, .size = {120, 80}, .parameters = {{{0.5F, 3, 0, 0}}},
                       .time = seconds});
```

## Materials: shaders of your own

**Experimental**, see [What stays compatible](#what-stays-compatible).

A material is a fragment shader for the inside of an element. You write what color each pixel
has; the engine keeps the vertices, transforms, rounded corners, clips, draw order and
batching. The shader is a `.sc` file in bgfx's dialect of GLSL with one function:

```glsl
// shaders/fade.sc: the element's color, fading out to the right.
vec4 material(Element element)
{
	vec4 color = element.color;
	color.a *= 1.0 - element.uv.x;
	return color;
}
```

It returns red, green, blue and alpha from 0 to 1 (more or less is cut off), **not** multiplied
by alpha. All colors in a shader, in and out, are sRGB values like everywhere in PLUM, with
either [color blending](#color-blending): `mix()` and `*` calculate with those values, and with
`Linear` the engine turns the result into light before it blends. Edges and clips are cut
afterwards, so a shader cannot draw outside its element. What it gets:

| `element.` | Type | Meaning |
|---|---|---|
| `position` | `vec2` | From the element's top left corner, y down, in its own units (logical pixels unless it is scaled). |
| `size` | `vec2` | Width and height in the same units. |
| `uv` | `vec2` | `position / size`: 0 to 1 over the element. |
| `distance` | `float` | To the rounded outline: negative inside. |
| `pixel` | `float` | The length of a physical pixel. `clamp((edge - x) / element.pixel + 0.5, 0.0, 1.0)` is an edge as sharp as the engine's own. |
| `coverage` | `float` | How much of the pixel is inside the outline and the clips. It is applied for you. |
| `color` | `vec4` | The element's color (`BoxVisual::color`, `InteractiveColors`, `Themed::box`). |
| `p0`, `p1`, `p2`, `p3` | `vec4` | The element's parameters. |
| `time` | `float` | Seconds, the UI's clock. Only in files with the line `#define MATERIAL_USES_TIME`. |

`elementImage(element, uv)` reads the element's image (0 to 1 from its top left corner; outside,
its edge goes on), white if it has none.

**Compiling.** In CMake, inside PLUM's build and with the installed package:

```cmake
plum_add_shaders(my_app shaders)  # every shaders/**/*.sc
```

```cpp
#include "my_app_shaders.hpp"  // generated: <target>_shaders, or NAME <name>

plum::registerMaterials(world, renderer, my_app_shaders());  // once, after the UiSystem is made
```

Materials of one program share their names. Another shader under a name that is taken replaces the first, with a
warning; registering the same one again is fine. A library puts its name before its own
(`plum_add_shaders` names them by directory: `shaders/my-widgets/glow.sc`).

A material is called as its file: `fade`, or `effects/glow` for `shaders/effects/glow.sc`. Files
named `.glsl` (or `.sh`, as bgfx's own) in the directory are for code shared with `#include`. The build compiles each shader
for the graphics APIs of the platform (Vulkan and OpenGL on Linux and Windows, Metal on macOS,
where the other languages are compiled too so that their errors show, WebGL 2 on the web)
and puts it into the program. A shader that does not compile fails the
build with its name and the compiler's message. It takes bgfx's `shaderc`, which PLUM's native
package brings; for the web, Windows and portable Linux set `PLUM_SHADERC` (environment or CMake
variable) to a native one of the same bgfx version, as PLUM's `nix develop` shells do.

A Windows program can also run on Direct3D 11 (see [Windows](#windows-cross-compiled)), whose
shaders need Microsoft's compiler. Set `PLUM_SHADERC_D3D` as well, to a `shaderc` that has it;
in PLUM's repository `nix build .#shaderc-d3d` makes one that runs in Wine:

```sh
export PLUM_SHADERC_D3D="$(nix build .#shaderc-d3d --print-out-paths)/bin/shaderc-d3d"
```

Without it the program builds all the same (CMake prints a line about it). On Direct3D its
materials then show the checkerboard, and an error names `PLUM_SHADERC_D3D`.

**Time.** A material with `MATERIAL_USES_TIME` changes by itself, so its place is drawn again
every frame and it asks for those [frames](#on-demand-frames), but only while some of it is
inside the window and its clips. One without costs nothing until something about it changes. The
time starts again at 0 after an hour, because a `float` gets too coarse for smooth motion; use
periods that go into 3600 seconds and the jump cannot be seen. For motion that ends, animate a
parameter instead (`animate`, `Transition`): it asks for frames only as long as it runs.

**What it costs.** Elements with the same material and image texture share a draw call,
whatever their parameters, sizes, corners and clips, if nothing else is drawn between them. Every
change between a material and plain boxes, or another material, starts a new one; give many
small ones a `DrawOrder::z` of their own to keep them together. A material hides nothing behind
it (the engine does not know what the shader leaves open), so what it covers is drawn too.
On top of that comes the shader itself, once per pixel of the element; what the engine puts
around it costs as much as a box of the same size.

**For the web and phones** (GLSL ES 3.0): write constants as floats (`2.0`, not `2`), and no
`gl_` variables or textures of your own. Positions and time have `highp`. Other limits: there is
one image per element, and a shader changed while the program runs is not taken until the
next build.

## Your own textures: video, cameras, 3D views

**Experimental**, see [What stays compatible](#what-stays-compatible).

A picture that changes all the time, or that the GPU draws, is a texture your program makes with
bgfx. PLUM shows it like any other image and draws it again when you say that it changed. PLUM
does not decode video or play sound; that takes a library such as FFmpeg.

The program has to use the same bgfx library as PLUM. With the installed package or inside
PLUM's build link `bgfx::bgfx`.

**Pixels from the program** (video, a camera, a plot):

```cpp
// Once. No pixels here: bgfx cannot update a texture that was made with some.
bgfx::TextureHandle film = bgfx::createTexture2D(1280, 720, false, 1, bgfx::TextureFormat::RGBA8, BGFX_SAMPLER_UVW_CLAMP);
const plum::ImageId image = renderer.addExternalImage({.texture = film.idx, .size = {1280, 720}});
plum::spawn(window, plum::LayoutItem{plum::SizeRule::fixed(640), plum::SizeRule::fixed(360)},
            plum::ImageVisual{.image = plum::ImageHandle::borrowed(image, {1280, 720})});

// For each new picture, on the UI thread.
bgfx::updateTexture2D(film, 0, 0, 0, 0, 1280, 720, bgfx::copy(rgba.data(), rgba.size()));
renderer.imageChanged(image);
```

A thread that decodes hands its pictures over with [`UiPoster::post`](#other-threads-uiposter),
which also wakes a loop that draws [on demand](#on-demand-frames). A change made without a post or
input needs `requestFrame(world)`: `imageChanged` asks for no frame.

**Pictures the GPU draws** (a 3D view, YUV turned into colors by a shader of yours) go into a frame
buffer. bgfx draws its views in the order of their ids, so yours have to come before PLUM's:

```cpp
// Once, before the first frame.
const plum::ViewRange views = renderer.reserveViews(1);  // bgfx's view 0 is yours
bgfx::FrameBufferHandle scene = bgfx::createFrameBuffer(800, 600, bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_RT | BGFX_SAMPLER_UVW_CLAMP);
const plum::ImageId image = renderer.addExternalImage(
    {.texture = bgfx::getTexture(scene).idx, .size = {800, 600}, .renderTarget = true});

// When the scene changed.
bgfx::setViewFrameBuffer(views.first, scene);
bgfx::setViewRect(views.first, 0, 0, 800, 600);
drawScene(views.first);  // your bgfx::submit calls
renderer.imageChanged(image);
```

With `renderTarget` the picture is the right way up on OpenGL too, where the bottom row of what
the GPU draws comes first. In a program that [embeds](#embedding-in-a-game) PLUM the views are
divided by the program already, and `reserveViews` throws.

What to know:

- `imageChanged(image)` belongs before the `endFrame()` of the frame that shall show the change
  (in the function given to `Application::run` that is always so). Everything that shows
  the image is drawn again, in all windows; what does not show it is not. While you do not call it,
  the image costs nothing.
- **Draw into your frame buffers within the frame** (in the function given to `Application::run`),
  and call `setViewFrameBuffer` each time you draw, not once at the start: when the window has a new
  size, bgfx takes the frame buffers from all views, at `beginFrame()`. What was submitted before
  is then lost. Updating a texture has no such limit.
- Everything an image can do works: `cornerRadii`, `tint`, `uv`, turning, clipping,
  [materials](#materials-shaders-of-your-own), images along paths.
- **Do not call `bgfx::frame()`**, `reset` or `shutdown`: PLUM does.
- **Colors** are premultiplied by alpha; opaque pictures need nothing. With
  [linear blending](#color-blending) make the texture with `BGFX_TEXTURE_SRGB` as well.
- **No mipmaps** are made: a picture drawn at less than half its size flickers in fine details,
  unless the texture has mipmaps of your own.
- **Another size** is another texture: remove the image and add the new one.
- **At the end** call `removeImage(image)`, and destroy the texture after the `endFrame()` that
  follows, or once no more frames are drawn. PLUM never destroys it. `ImageHandle::borrowed`
  removes nothing either; what still shows a removed image draws nothing.

The sandbox does both (Settings > Picture...; `sandbox/own_textures.cpp`).

## Assets: images and fonts

- **Images:** `IImageCache::load(path)` loads PNG/JPEG/TGA/BMP once per path and returns an
  `ImageHandle` (reference-counted; the last copy frees the image; `ImageHandle::borrowed(id,
  size)` is one for an image that something else frees; an empty one has the id `kNoImage`). `add(ImageData)`
  uploads generated pixels (`makeImage(w, h, rgba)`). Small images share atlas pages and draw
  in one batch. Failures give the placeholder checkerboard.
- **Loading takes no time from the frames.** `load` returns before the pixels are there: it reads the
  size from the start of the file, so layout is right from the first frame, and a thread of the
  cache's reads and decodes the rest. Until then the image is drawn as nothing, for a small one a frame
  or two. For a large one show something of your own while `handle.isLoading()` (the sandbox: Settings >
  Picture..., "Load a large one"). `UiSystem` uploads what is ready at the start of an update and asks
  for frames while `isLoading()` of the cache; a program without it calls
  `uploadLoaded()` once per frame. Of a pair with `@2x`, the file that is loaded already is shown until the other
  is there.
  - `isMissing()` is known at once for a file that is not there or no image. For one with damaged
    pixels only the worker finds out: it is true once `isLoading()` ends, and the checkerboard has the
    image's size.
  - `finishLoading()` waits for all images: before a first frame that has to be complete.
  - `AssetConfig{.root = ..., .imagesInBackground = false}` loads within `load`, for tests and tools that
    look at the frame they just drew. `UiTest` does so, and the web build always, as it has no threads.
- **Images for fine screens:** put `name@2x.png`, the same picture with twice the pixels, beside
  `name.png` and go on naming `name.png` everywhere. A window with more than one physical pixel
  per logical one draws the finer file, others the ordinary one; two windows on different
  screens each draw theirs. A file is loaded when a window first needs it. The image's size
  (`ImageHandle::size()`, the default `ImageVisual::size`) stays that of `name.png` in logical
  pixels. With the `@2x` file alone, `name.png` still finds it (as does its own name), at half
  its pixels large. In `ImageVisual`, `PathImageVisual` and `ChainVisual` this happens by
  itself; for `IRenderer::drawImage` pass `handle.id(renderer.contentScale())`.
- **Fonts:** `IFontCache::load(path)` loads a TTF/OTF once per path and returns a
  `FontHandle`. In the ECS, give `TextVisual`/`TextField` a `fontPath` or a handle, or rely
  on the default font (`registerFontAssets`; `shareAssets(from, to)` gives a second world
  the same caches and default font, `assetRoot(world)` tells their directory, `imageCache(world)` and
  `fontCache(world)` the caches); for `IRenderer::drawText` pass
  `handle.id()`. Fonts start with printable ASCII; any other glyph is built the first time
  text uses it (characters the font lacks show as a box). A missing font gives an empty
  handle, and its text is not drawn.
- **Changed files while the program runs:** see [below](#changing-images-and-fonts-while-the-application-runs).
- **Shaping:** all text is shaped by HarfBuzz, line by line: kerning, ligatures (Inter
  turns `->` into an arrow), combining marks placed on their base, and complex scripts the
  font covers. Drawing, `measureText`, layout, wrapping and the text field's caret and
  selection all use the same shaped runs, so they agree. `SlugFont::shape(line)` returns a
  `ShapedRun` (glyph ids, clusters, advances, offsets in em; `caretAt(byte)`,
  `offsetAt(x)`), cached per string (`shapeCacheStats()` counts hits and misses for
  profiling; `resetShapeCacheStats()` zeroes them). Inside a ligature the caret is spread evenly over it.
  OpenType features: `Text::features`, `TextVisual::features` and `TextField::features`
  take HarfBuzz feature strings, comma separated: `"tnum"` (tabular digits: numbers that
  change keep their width), `"-liga"`/`"-calt"` (no ligatures / contextual alternates),
  `"ss01"`, `"cv05=2"`; measuring, layout and editing use them too.
- **Right-to-left text (bidi):** each paragraph (up to its `\n`) is ordered for display by the
  Unicode Bidirectional Algorithm (UAX #9): one starting with Hebrew or Arabic runs
  right to left, Latin words and numbers inside it keep their order, and right-to-left words inside
  left-to-right text are reversed in place. Carets sit on a character's leading edge
  (right edge in right-to-left runs), clicks pick the nearest caret, and selections across
  direction changes are drawn as several boxes (`ShapedRun::spans`). Arrow keys move
  logically (through the text order), as in most editors.
- <a id="bidi-controls"></a>**Direction controls:** where a sentence is put together from parts whose
  direction is not known, such as a name or a file from the user, put U+2068 (FSI) before the part and
  U+2069 (PDI) behind it: `"\u2068" + name + "\u2069"`. The part then has the direction of its own first
  letter and does not mix with the digits and punctuation around it. The other controls of Unicode
  (LRI, RLI, LRE, RLE, LRO, RLO, PDF, and the marks LRM, RLM and ALM) work too. They are invisible and
  take no room, whatever the font. In fields the arrow keys, Backspace and Delete go by the characters
  people see: a control in between is passed over and stays, but a pair that encloses nothing any
  more is erased with its last character.
- <a id="paragraph-direction"></a>**Paragraph direction:** with `TextDirection::Auto` a paragraph has the
  direction of its first letter that has one; `LeftToRight` and `RightToLeft` set it for all
  paragraphs of a text (`TextVisual::direction`, `TextField::direction`, `Text::direction`).
  It orders the parts of a line (in `RightToLeft`, "Save." shows its full stop on the left) and tells
  `TextAlign::Start` and `End` their sides: `Start` is the right edge of a right-to-left
  paragraph. Set it where the text cannot tell, such as numbers, Latin names and mixed sentences in
  a Hebrew or Arabic UI. All lines a paragraph wraps to have its direction, also one with Latin words
  only. If you draw the lines of `wrapLines` yourself, pass each line's `order()` on (`Text::direction`
  and `levels` take `TextLine::direction` and `levels`), or it is ordered as a paragraph of its own.
- <a id="line-breaking"></a>**Line breaking:** wrapped text (`TextVisual::wrap`, multi-line
  fields, `wrapLines`) breaks by Unicode's rules (UAX #14), whatever the font: behind spaces,
  hyphens and slashes, and between Chinese, Japanese and Korean characters, but not before
  closing punctuation, a small kana or a long sound mark, nor behind an opening bracket.
  Spaces at a line's end hang over it. `\n` always breaks. A no-break space (U+00A0) and a
  no-break hyphen (U+2011) hold together what they join; a zero width space (U+200B) allows a
  break; a soft hyphen (U+00AD) does too and is only visible, as a hyphen, where a line ends
  with it. A word wider than the line starts a line of its own and is split between
  characters (accents and joined emoji stay whole); so is Thai, Lao, Khmer and Burmese, which have no
  spaces between words, unless the program loads [their words](#words-without-spaces). Layout never makes text narrower than its widest
  unbreakable part (`narrowestWrap`), so it is split only where a fixed width forces it.
- **Fallback fonts:** `fontHandle.setFallbacks({hebrew, arabic})` gives a font a chain of
  fonts for characters it lacks (the handle keeps them loaded; it applies wherever the
  cached font is used, including the scene's default font). Shaping splits each line into
  runs by the first font that has each character (spaces join a run only between two of
  its characters; combining marks stay with their base), and the renderer draws each run
  from its own font. Characters no font has show the main font's box. Test fonts:
  `assets/fonts/NotoSansHebrew-Regular.ttf`, `NotoSansArabic-Regular.ttf`,
  `NotoSansThai-Regular.ttf`, `NotoSansCJK-Regular.otf` (OFL, see
  `LICENSE-Noto.txt`; made by `tools/make_test_fonts.sh`).
- **For code:** `assets/fonts/JetBrainsMonoNL-Regular.ttf`, all characters equally wide and without
  ligatures (`->` stays two characters). OFL: ship `LICENSE-JetBrainsMono.txt` with it.

<a id="words-without-spaces"></a>**Thai, Lao, Khmer and Burmese** are written without spaces between words, so only a
list of words tells where a line may break. PLUM has one for each; a program gets those it links, as files beside its
other assets, on every platform and in its packages:

```cmake
target_link_libraries(my_app PRIVATE Plum::words_thai)  # also words_lao, words_khmer, words_burmese
plum_add_assets(my_app assets)
```

```cpp
fonts->loadWords("words-thai/thai.words");  // fonts: the IFontCache, at the start of the program
```

- Lines then break between words, and Ctrl/Alt+arrows, erasing by word, double clicks and screen readers
  take one word at a time. It counts for all fonts of the cache, those loaded later too.
- Several lists can be loaded. `unloadWords()` forgets them all. Both lay all texts out again; while the program
  runs, call them from a function posted with [`uiPoster(world)`](#other-threads-uiposter), so that fonts do
  not change in the middle of a frame.
- Sizes, in the package and in memory: Thai 108 KB (26,000 words), Lao 139 KB (31,000), Burmese 210 KB (41,000),
  Khmer 376 KB (81,000). Without a list nothing is added to a program, and texts in other scripts cost the same with one.
- Names and other words that are not in a list stay together as far as the known words around them allow. A zero width
  space (U+200B) in the text sets a break by hand, a word joiner (U+2060) prevents one.
- The words come from ICU's dictionaries, each under its own permissive licence: `LICENSE.txt` beside the list, which
  the package of your program contains.
- For words of your own (product names, another language in these scripts) make a list from a text file with one word per
  line, `python3 tools/words/word_list.py words.txt my.words` in PLUM's sources, and load it as well.
- The font has to have the letters: give yours a fallback such as Noto Sans Thai.
- Without `IFontCache`: `SlugFont::setWordLists` and `WordList` (`plum/text/word_list.hpp`). `wordStartsWithin` gives the
  words of any text, for a search or a word count.

Paths are relative to `AssetConfig::root`. For assets shipped next to the program use
`programDirectory()` (`plum/assets/program_directory.hpp`: the directory of the running
program's file, empty in a browser); an absolute path after the `/` replaces it, so one line
serves both kinds of build:

```cpp
plum::AssetConfig{.root = plum::programDirectory() / PLUM_APP_ASSETS_DIR}  // "assets", or an absolute path
```

### Changing images and fonts while the application runs

`dev/asset_files.hpp` (`Plum::dev`; builds with `PLUM_DEV_TOOLS`)

```cpp
plum::registerImageAssets(world, images);
plum::registerFontAssets(world, fonts, "fonts/Inter-Regular.ttf");
plum::dev::watchAssets(world);  // after the caches are registered
```

From then on an image or font saved in the asset folder (`assetRoot(world)`) replaces what the
caches hold: every handle shows the new one, and what shows it is laid out and drawn again, in
all windows and in the Inspector.

- `watchAssets(world, AssetWatchConfig{interval, reloaded})`: `reloaded` is called on the UI
  thread with an `AssetReload{file, error}` for each changed file that was in use; without it a
  line goes to stderr. A thread looks at the files every `interval` (300 ms) and wakes a
  sleeping loop through `setUiWakeup`. Files nobody loaded are ignored.
- **A broken, half-written or deleted file** leaves what was loaded and is reported once; it is
  read again when it changes.
- **Sizes:** `ImageHandle::size()` is the new file's. An `ImageVisual::size` that was the
  image's own size follows it; one you chose stays (one you chose that equals the image's own
  cannot be told apart and follows). `slices` stay as they are. A `name@2x.png` that appears,
  or changes, is used where it was used before.
- The files of [widget libraries](#widgets-in-a-library) are followed as well, in the library's own folder.
- **Fonts** keep their fallbacks, and fonts that have the changed one as a fallback follow
  (fallbacks set with `FontHandle::setFallbacks`). `FontHandle::id()` and `ImageHandle::id()`
  change with the file: ask the handle in each frame, as the ECS does, rather than keep an id.
- A file that could not be loaded in the first place shows the placeholder (or no text) until
  the component is set again: nothing remembers who asked for it.
- On Windows and in portable Linux builds the program reads a copy of the folder that the
  build makes: save there, or build again while the program runs. On the web nothing is
  followed: the files are part of the page, and there is no folder to look at.
- Without the ECS, and for files outside the folder: `IImageCache::reload(path)` and
  `IFontCache::reload(path)` read one file again. They return whether it was in use and throw
  when it cannot be read.

## Widgets in a library

Widgets that several programs use, or that you want to give to others, go into a library of their
own. `widget-template/` is one to start from, with a widget, a gallery to try it in and a test:

```sh
nix flake init -t github:OneBit74/plum/release#widgets
```

A program takes such a library **as source** and compiles it itself: with `FetchContent`, a git submodule or
a flake input. It then always has the program's compiler, options and PLUM; compiled libraries of C++ do not
fit another compiler or another PLUM. Its README shows how a program adds it. Known libraries are
listed in [WIDGETS.md](WIDGETS.md).

### plum_widget_library

```cmake
if(NOT TARGET Plum::ecs)  # there already when a program that has PLUM adds this library
  find_package(Plum 0.3 REQUIRED)
endif()
add_library(my_widgets STATIC src/rating.cpp)
plum_widget_library(my_widgets NAME my-widgets ALIAS My::widgets PLUM 0.3 ASSETS assets)
plum_add_templates(my_widgets templates INCLUDES include/my_widgets/rating.hpp)
```

`plum_widget_library(<target> [NAME <name>] [ALIAS <Namespace::name>] [PLUM <version>] [ASSETS <directory>] [NOTICES <file>...])`
links `Plum::ecs` and passes on the directory `include/`, if there is one.

- `NAME`: what sets the library apart from others, in small letters, digits and `-`. Default: the target's name with
  `-` for `_`. A program cannot link two libraries of one name.
- `ALIAS`: what programs link.
- `PLUM`: the version the library is written for. With a PLUM that does not fit (until 1.0: another minor
  version, or an older patch) CMake stops and says so.
- `ASSETS`: images and fonts. `star.png` in it is `my-widgets/star.png` for the code, in every program that
  calls `plum_add_assets`, on every platform, and installed by `plum_package`. A program replaces one by
  having a file of that path in its own assets. A program that links the library without calling
  `plum_add_assets` gets a warning from CMake.
- `NOTICES`: licence texts that programs have to pass on; `plum_package` installs them. Default: `LICENSE` beside the
  `CMakeLists.txt`.

A library can link other widget libraries; the program gets the assets and notices of all of them. Add a library
before the program that links it (`add_subdirectory`, `FetchContent`); CMake stops if it comes after. In development
builds on macOS and Linux the files are read where the library has them (`libraryAssets()`,
`plum/assets/library_assets.hpp`), and [followed](#changing-images-and-fonts-while-the-application-runs) when they change.
Where a path leads is looked up once while its image or font is in use; a reload looks again.

### Conventions

What a program expects of a library, and what keeps two of them out of each other's way:

- **One function `install(world)`** (with a config struct, if there is something to choose) makes everything known:
  `reflect` for the components, [behaviors](#behaviors), [templates](#a-folder-of-template-files), materials. A program
  calls it after making the `UiSystem`. It can be called again without effect, since two parts of a
  program may both need the library: a tag on the world remembers it.
- **Names begin with the library's:** templates (`my-widgets/Rating`), behaviors, materials, assets. The world has one
  list of each. No dots in template names: flecs takes them for paths. Components need nothing, they have
  their C++ namespace.
- **State and events as the engine's widgets have them:** a component with what the program sets, an event
  (`ValueChanged`) for what the user changed and only for that, and `bind` works by itself.
- **Colors and radii from the [theme](#theming)** (`Themed`, `surface()`), so that the widget fits into every program.
- **Keys and screen readers:** `Focusable`, [`Adjustable`](#tags) with `localArrow` for a value, `FocusesParent` on parts
  that are clicked, [`Accessible`](#accessible) with role, name and number.
- **Only public headers:** nothing in a namespace `detail` ([what stays compatible](#what-stays-compatible)).

### Testing widgets

[`UiTest`](#testing-a-ui) drives a widget as a user does, without a window or a GPU. A widget's own test has its
entities at hand, and may look at more than its name:

```cpp
plum::testing::UiTest test{{.assets = plum::programDirectory() / PLUM_APP_ASSETS_DIR}};
my_widgets::install(test.world());
const flecs::entity rating = my_widgets::makeRating(test.root(), {.value = 2});
test.press(plum::Key::Tab);
test.press(plum::Key::Right);
assert(rating.get<my_widgets::Rating>().value == 3);
assert(test.accessNode(rating)->number == 3.0);
```

The test's `CMakeLists.txt` calls `plum_add_assets(<test>)`, which brings the libraries' assets. How a widget looks is
for the eyes, in the gallery.

## Dev mode and the Inspector

`dev/dev_mode.hpp` (`Plum::dev`; design: `docs/design/dev-mode-and-templates.md`). Dev
mode opens the **Inspector**, a window of its own that looks into the application's UI.
It is built only with the CMake option `PLUM_DEV_TOOLS` (on in the debug, gles and web
presets); without it every function below is an empty inline function and `UiSystem` has no
dev hook, so the same application code builds and costs nothing:

```cpp
plum::dev::install(ui, {.clipboard = clipboard});  // after setWindowSystem, setAccessibility, setSettings
...
plum::dev::setEnabled(ui, true);  // or press F12 in the main window
```

| Function | Meaning |
|---|---|
| `install(ui, DevToolsConfig{toggleKey, clipboard})` | Connects dev tools to `ui` with dev mode off; from then on `toggleKey` (default F12, `Key::Unknown`: none) pressed in the main window or the Inspector toggles it. A second call changes the configuration. |
| `setEnabled(ui, on)`, `isEnabled(ui)` | Turns dev mode on (the Inspector opens in the next update) or off (it closes). The Inspector's close button turns it off too. Installs with the defaults if needed. |
| `inspectorWindow(ui)` | The Inspector's `NativeWindow` entity, in the Inspector's own world; invalid while off. |
| `select(ui, entity)`, `selected(ui)` | Selects an entity of the application's world in the Inspector (its entity tree opens the ancestors and marks the row), or clears the selection with an invalid entity; the selected entity, invalid when none is or it was deleted. The selection is kept while dev mode is off. |
| `selectSeveral(ui, entities)`, `selectedAll(ui)` | The same for several entities (`plum/dev/inspector_parts.hpp`): the first is the current one, which `selected` returns; all of the scene, or all of one template. For tests and tools. |
| `entityTree(ui)` | The entity tree's `TreeView` (in the Inspector's world; item keys are the application's entity ids), invalid while off. For tests and tools. |
| `templateTree(ui)` | The `TreeView` of the Templates panel, as `entityTree`. `select` with a template's entity shows it there. For tests and tools. |
| `detailEditor(ui, component, path)` | The detail panel's editor of a field of the selected entity (in the Inspector's world): `component` is the application's, `path` as `readField` names it (`"size.x"`; an optional's presence checkbox `"color?"`). Invalid while the field is not shown. For tests and tools. |
| `setSelectMode(ui, on)`, `selectMode(ui)` | Select mode (on whenever dev mode opens; `selectMode` is false while dev mode is off): clicks in the application's windows select what is drawn there and the entity under the pointer is outlined (below). |
| `hovered(ui)` | The entity under the pointer in select mode, invalid when none. |
| `handlePosition(ui, Handle)` | Where a handle of the selection is drawn (its center, in the coordinates of the application's window that shows the selection; `Handle::Move`: the center of the area that moves it; `Handle::Pivot`: the point turns go about); nullopt while off, with nothing selected, or when the selection has no such handle. For tests and tools. |
| `handleReadout(ui)` | What the label beside the pointer says while a handle is dragged (`"120 × 80"`, `"45°"`), else `""`. For tests and tools. |
| `renderView(ui)`, `renderViewTransform(ui)`, `renderViewHandlePosition(ui, Handle)`, `renderViewHovered(ui)` | The render view's panel (in the Inspector's world; invalid while off), the transform from the application's window pixels to the Inspector window's it last drew with (nullopt when it drew nothing; its scale is the zoom), where a handle of the selection is drawn in the view (Inspector window pixels; nullopt when the view does not show the selection), and the entity outlined under the pointer in the view. For tests and tools. |
| `selectAsset(ui, path)`, `selectedAsset(ui)` | Selects a file or folder in the Assets panel (relative to the asset root, `/` between folders; `""`: nothing), opens the folders around it and clears a filter that would hide it; what is selected there, empty when nothing is. A path that does not exist is dropped when the panel looks. Kept while dev mode is off. |
| `assetTree(ui)`, `assetPreview(ui)` | The Assets panel's `TreeView` and its preview pane (in the Inspector's world), invalid while off. For tests and tools. |
| `themeList(ui)`, `themeEditor(ui, name)` | The Theme panel's `Dropdown` of themes, and the editor of a value of the shown theme (a `ColorPicker` for `"Accent"`, a `NumberField` for `"windowRadius"`), in the Inspector's world; invalid while off. For tests and tools. |
| `undoStack(ui)` | The Inspector's `UndoStack`: every change it made to the application's world, as undo steps (labels such as `Change BoxVisual.size.x`, `Add Tooltip`, `Turn Button`). Null before dev tools are installed. |
| `kAvailable` | Whether this build has dev tools. |
| `kDevLayer` | 255: the draw layer dev tools use in the application's window. |

- **Its own world.** The Inspector's entities live in a flecs world of their own with its
  own `UiSystem`: the application's queries never see them. It shares the application's
  window system, main window, renderer, image and font caches (`shareAssets`), settings
  store (its keys start with `plum-dev/`; the Inspector keeps its place and size) and
  screen-reader connection (its window only, `AccessWindows::NativeOnly`). Its frame
  demands are passed to the application's world, so `nextFrameIn(world)` covers them.
- **Panels in a dock.** The entity tree (tab *Entities*), the templates (*Templates*) and the
  asset browser (*Assets*) and the themes (*Theme*), behind it at first, the render view (*Render*) below them
  and the detail panel (*Details*) at the right are tabs of a `DockSpace` (see `DockSpace`): drag a tab
  onto an edge of another panel to put it beside, into the middle to stack it there, or
  out of the window into a window of its own (in the page: a window on the dev layer).
  Closing such a window puts its panels back into the dock; turning dev mode off closes
  them with the Inspector. The arrangement is kept (`plum-dev/dock`); panels torn off into
  windows come back docked. An arrangement kept by an older version stays as it was: drag the
  tab *Render* below the tree for the new one. A panel in the background of its stack does no work (the
  render view is not fitted or drawn).
- **The entity tree** lists the application's root and its native windows with their
  descendants, one row per entity: its name if it has one, what it is (`Button "OK"`,
  `Text "Volume"`, `Column`, `Window "Tools"`...) and its index (`#543`). A row, a column or a
  grid without a name says the first text directly in it (`Column "Volume"`), and a named part of a template
  its part's name first (`cover: Box`). An icon before it
  says what shows on screen: a window, a button, another widget, a text, an image, a path
  or a box (also a container with a background); entities that draw nothing have none. The
  templates' tree has the same icons. An instance of a [template](#templates) has the
  template's name first (`<Card> Column`); **Filter** with `<Card>` lists them. It is rebuilt
  from the application's world after each application update, for the expanded entities
  only (collapsed ones cost nothing but a check for children), so it follows additions,
  deletions and moves in the same frame. A click selects an entity (`selected(ui)`).
  **Filter** lists every entity whose line contains the typed text (any case) with its
  ancestors, opened; clearing it restores what was open. **Widget parts** shows the
  entities widgets made for themselves (tagged `WidgetPart`: a button's label, a slider's
  knob, a tree's rows; the application's entities inside them are listed either way);
  **Observers** shows flecs observers and systems (an entity's `observe` handlers are its
  children). Beside these switches: the number of scene entities.
- **Several entities:** Ctrl+click (Cmd on a Mac) and Shift+click in the entity tree or the templates'
  tree select more than one; so do Shift with the arrow keys, Ctrl+Space and Ctrl+A. What the
  trees' menu and keys do is then done with all of them, as one undo step and in the order of the
  tree: Delete, Duplicate, Copy, Cut, Paste of several, Move up and Move down, a drag, Alt+arrows. An entity
  selected together with one it is inside counts once, as a part of that. When one of them does not allow it
  (a window, a widget's part, a template that another one uses) nothing is done, and a line above the tree says why.
  Adding children, making templates and pinning are for one entity. The details show what all of
  them have (see *The detail panel*), and one set of handles moves, turns and scales them (see *Handles*).
- **Editing the structure** in the entity tree, each change an undo step (`Add Box`,
  `Delete Button`, `Move Column`...):
  - *Drag* a row onto another: onto its middle to make it a child (the last), onto its
    upper or lower edge to put it before or after it, also under another parent.
  - *Right click* a row (it is selected) for a menu: **Add child** (Empty, Box, Text, Row,
    Column, Button, and in submenus **Controls**: checkbox, switch, radio buttons, slider,
    number field, text field, dropdown, color picker, progress bar; **Containers**: scroll
    area, tabs and a split pane, these two with two pages or panes to start with; the last
    child, then selected), **Duplicate**, **Copy**, **Cut**,
    **Paste** (as the selection's last child; after Cut it moves the entity itself),
    **Move up** / **Move down** (among the siblings the tree shows), **Delete** (the parent
    is selected); **Add instance** (of a template), **Make template**, **Make variant** and
    **Edit template** (see *Editing templates*), **Pin details** and **Pin render view** (see *Pinned panels*). The menu shows the keys, which work in the tree without it: Delete, Ctrl+D, Ctrl+C, Ctrl+X, Ctrl+V (Cmd on a Mac),
    Alt+arrows (up and down among the siblings, left out of the parent, right into the sibling before it).
  - The tree's roots (the application's root, its native windows) and widget parts are
    not moved, copied or deleted; nothing goes into its own subtree.
  - Lists and tables are not in the menu: their rows come from your code.
  - Copies are made by `cloneSubtree` (see [Copying an entity with its
    subtree](#copying-an-entity-with-its-subtree)): they have no event handlers. A
    deleted entity is kept, disabled (`flecs::Disabled`), under `plum-dev-deleted` outside
    the scene so undo brings it back whole, handlers included. Moves keep the entity's own
    `Transform2D`, so a freely placed entity is placed relative to its new parent.
  The tree view makes rows only for what is in view, so a fully expanded tree of 1261
  entities adds about 0.6 ms per frame (ui_bench, an M-series Mac; 2461: 1 ms), mostly
  rebuilding the item list; collapsed, nothing measurable.
- **The detail panel** (right of the tree) shows the selected entity's components, one
  section each, with a header that folds it (kept per component while other entities are
  selected): first what the application sets, then components without a description
  (by name and size; describe yours with `reflect<C>`, below), then a section **Tags**:
  the entity's tags (components without data) as chips, with a remove button (×) on
  described ones the application sets (`KeepsFocus`) and dimmed when the engine sets them
  (`Hovered`); last a section **Computed**: what the engine computes (read only:
  `LayoutRect`, `WorldTransform2D`...), a section each inside it. Both have a tinted
  header, fold as a whole and are left out when the entity has nothing for them. Internal components are
  only counted. Each described field gets an editor by its type: numbers a `NumberField` (drag sideways on it to change the value)
  without buttons (2 decimals for floats; Up/Down step by 1), `bool` a `Checkbox`, enums a
  `Dropdown` of their names, strings a text field (written as typed), small vectors
  (`vec2`, `vec4`, padding) a number field per member with a letter before it (`x` and `y`; `L T R B`
  for the sides, `TL TR BR BL` for corners), colors (members marked with
  `markColors`, which every engine color is, such as `InteractiveColors::hovered`; else
  `vec4`s named like a color) a swatch (grey squares show behind a translucent color) that opens a `ColorPicker`, structs such
  as `SizeRule` their members indented below their name, `std::optional` a checkbox
  (has a value) and the value's editor (editing it sets it), and everything else (lists,
  entities, 64-bit keys) its JSON in a text field, applied on Enter or when it loses
  focus (JSON that does not fit goes back). Editors follow the application's values every
  frame, except a text being typed. An edit is laid out before the frame is drawn.
  A field without effect says what counts instead: `→ Accent (Themed.box)` beside a box's
  color, `→ 164 × 48 (layout)` beside its size. Its value is dimmed but can be edited, as it
  counts again once the other is gone; a click on the note goes to the component that decides.
  Computed values are shown the same way as text: numbers without JSON noise, vectors as
  their numbers (`350, 23`), enums by name, colors as a swatch and hex, structs as their
  members; a `WorldTransform2D`'s matrix as the position, rotation (degrees) and scale it
  places with.
  **Add component** lists the described components the entity lacks, grouped by what
  they are for (the engine's groups, `engineComponentGroups()`: Placement, Layout,
  Visuals, Theme, Input, Focus and keys, Controls, Panels, Popups and windows, Other; then
  the application's groups by name; then application components without a group, under
  "Application"), by name within a group; each section of an
  editable component has a remove button (×).
  With several entities selected the panel shows the components that all of them have. Where their values
  differ it says "–"; of a vector each number on its own. An edit is for all, as one undo step: a new `size.x`
  leaves each its `size.y`. A number that differs is dragged or stepped from the current entity's value, and
  Escape gives each its own back. **Add component** adds to those that lack it, × removes from all. What an
  entity does differently from its template, and what counts instead of a field, is shown for one entity only.
- **Undo:** every edit, addition and removal is a step on the Inspector's undo stack
  (`undoStack(ui)`): the Undo and Redo buttons at the top of the window (their tooltips name the
  step, and they are dimmed without one) and Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y (Cmd on a Mac) in the
  Inspector's window and those torn off it go through it; a
  drag on a color or a typing burst is one step. A text field with focus keeps the
  shortcuts for its own text. Removing a widget's component (a `Checkbox`) leaves the parts
  it made; adding it back makes new ones.
- **Select mode** (the Inspector's "Select in the application" switch, Ctrl+Shift+C /
  Cmd+Shift+C in any of the application's windows or the Inspector; on whenever dev mode
  opens): the application's windows, its native windows included, get no pointer input
  (no hover, clicks or wheel); keys still reach them. The entity drawn under the pointer
  (`pickVisual`: interactive or not, in its own turned and scaled coordinates, behind
  modals too) is tinted and outlined where it is drawn, with a label: its line from the
  tree, its size, and the scale it is shown at when not 100%. A click selects it; a click
  on the same place again (within 4 px) selects the selection's parent, up to the
  window's root, so widget parts (a button's label) lead to their widget. With select
  mode off the application works and **Alt+click** selects (the application sees nothing
  of that press). Browsers may keep Ctrl+Shift+C for their own developer tools (Chrome):
  use the switch there.
- **Breadcrumb:** above the detail panel the selected entity's ancestors, from the
  window's root to its parent, on one line; where they do not fit, the nearest show and the wheel
  scrolls to the others. A click selects one. Each is called by its name, its part's name, its template
  (`<Card>`) or what it is.
- **Back and forward:** the arrow buttons before the breadcrumb go back to the entity that was
  selected before, however the selection got away from it (the breadcrumb, a tree, **Edit
  template**, a list, a click in the application), and forward again; so do Ctrl+[ and Ctrl+]
  (Cmd on a Mac) in the Inspector's windows. Their tooltips name where they lead; they are dimmed
  when there is nothing. Going through a tree with the arrow keys counts as one step, and deleted
  entities are passed over. Several entities are one step, also while you add some and take others
  away, and come back together. In a web page use the buttons: the browser may take those keys
  for its own pages.
- **Pinned panels:** **Pin** in the details or above the render view (also *Pin details* and *Pin
  render view* in the trees' menu) opens another tab that stays on that entity while the others
  follow the selection: to compare entities, or to change one and watch another. Pin as many as
  you like. Each opens beside the panel that follows the selection and the pins already there, all
  as wide; where the pane gets too narrow for that (soonest for details), as a tab behind that panel. They are tabs like the others: drag them where you want
  them, or into a window of their own. There is still one selection: a click in a pinned render
  view, or on its details' breadcrumb, selects as anywhere else, and the pinned panel stays.
  Edits in pinned details change their own entity. A pinned template is shown as a whole, so a
  variant and its base can be looked at together. **Unpin**, or closing its window, ends it; the other panels go back to their
  places when their window is closed. The
  panel of a deleted entity says so, and shows it again when Undo brings it back. Pins are kept
  while the program runs, not across a restart.
- **Handles:** the selection is outlined in the application's window that shows it, turned
  and scaled as it is drawn, with handles as large on screen however it is scaled; drawn on
  `kDevLayer` from the Inspector's world, so no pick, focus or screen reader of the
  application sees them and dragging one never changes the selection. Around an entity
  with a side shorter than 44 px on screen they stand off it, so they neither cover it nor each other;
  the outline stays on it, and a drag starts from its size as always. In select mode and
  outside it a press on a handle is the Inspector's (the application sees nothing of it):
  - the **round handle** above the top edge turns the entity about the **pivot** (the
    ring; `Transform2D::rotation`, and for a free entity the position that keeps the pivot
    where it is); **Shift** turns in 15-degree steps. The pivot starts at a free entity's
    center; in select mode it can be dragged anywhere (not on an entity under 20 px on
    screen: a press there moves the entity) and snaps to the handles and the
    center within 6 px. It is the Inspector's, not part of the entity: it is kept while the
    entity stays selected and takes no undo step. An entity a layout places turns about
    its origin (layout owns its position), where its pivot stays;
  - the **corners and edge middles** **resize** an entity with a layout size (a
    `LayoutRect`: laid out, or a layout root such as a panel): the value of its
    `LayoutItem` rule on the dragged axis changes, pixels for a fixed rule, the share for
    a percent rule, and layout places everything again. An **image** without such rules
    (one dropped from the Assets panel, laid out or free) gets another
    `ImageVisual::size`. A rule never changes its kind:
    any other axis whose rule is fit or grow (or that has no `LayoutItem`) stays as it is,
    also an image's that its container stretches, and a handle that only reaches such axes is drawn hollow; change the rule in the detail
    panel first. **Shift** keeps the proportions when both axes can be resized (from an
    edge, the other axis grows from its middle). Anything else they **scale**
    (`Transform2D::scale`; edges one axis, **Shift** keeps the proportions). **Alt**
    always scales. A free entity keeps the
    opposite corner or edge in place either way; a laid-out one scales about its origin;
  - the **area inside the outline** moves a free entity (`Transform2D::position`, in its
    parent's turned and scaled coordinates), in select mode only and once the pointer has
    gone 3 px: a press released before that is a click there (the first click after a
    drag selects what is there, the next one steps up). Entities a `LayoutContainer`
    places cannot be moved (layout writes their position; make one `Floating` to move it).
    Windows (the application's root, native windows) are outlined only.
  - **Several** selected entities are outlined each, with one upright frame around all of them. The area
    inside it moves them, the round handle turns them about the frame's center (Shift: 15-degree steps) and the
    corners scale them about it, always in proportion; a group is not resized. The arrow keys move them too.
    An entity inside another selected one goes along with that. Those a layout places have a dimmer outline: a move
    leaves them where they are, and the label beside the pointer says how many; turned and scaled they stay in
    their places. Entities in another window than the current one, or not in the render view, are left out.
    A click in the frame selects one entity again.
  The pointer's shape says what a handle does: arrows the way it resizes or scales (turned
  with the entity), a cross on the round handle, the move shape on the area and the pivot, and
  "not allowed" on a hollow handle. While a handle is dragged a label beside the pointer says what comes of it: the position,
  the angle in degrees, the size layout gives it, or the scale in percent. **Escape**
  cancels the drag: everything is as before it, without an undo step, and the application
  sees nothing of that Escape.
  In select mode the **arrow keys** move a free entity by a pixel of the window, with
  **Shift** by ten (one a layout places stays, and the keys are the application's then). A
  held key is one undo step. Both work in the main window and in native windows.
  Each drag is one undo step (`Move Button`, `Turn Button`, `Scale Box`, `Resize Box`),
  written through `writeField`, so layout and observers see every change as it happens.
  The overlays are drawn into the window's draw list like the application's quads, so
  partial redraws and kept frames cover them (GPU test `gpu_dev_overlay`).
- **Render view:** (below the lists at first) an entity and its subtree are drawn on their
  own, fitted into the panel (enlarged at most 4 times, centered, on whole pixels, with
  room above for the rotate handle) over checkered squares that show where it is
  translucent. Its header names the entity it shows (its *root*): the entity selected in
  the tree, the breadcrumb or the application. A click in the view selects what is drawn
  there and the view keeps showing its root, so it works like a small canvas of that
  entity; **Show the selection** then shows the selection alone. A click in the view selects within the root as
  select mode does in the application: what is drawn on top there, and on the same place
  again the selection's parent, and so on up to the root, where it stops (on nothing: the
  root). A press on one of the selection's handles that is released where it went down
  counts as a click, so a small entity covered by its handles can still be clicked through. The selection's handles are drawn over the view and work as in the
  application's windows: move (by the area inside the outline), resize or scale (Alt,
  Shift), turn (Shift: 15 degrees), the pivot (shared with the application's window),
  each drag one undo step; of several entities of the scene the view shows the nearest one around
  all of them; the view keeps its fit while a handle is dragged and fits the
  result at the release. The entity under the pointer is outlined in the view with its
  label, as in select mode. After a click in the view the arrow keys move the selection as
  above. The wheel pans the view, and so does a drag with the middle button, or with the
  left one while Space is held (after a click in the view); Ctrl+wheel (Cmd+wheel on a Mac, a
  pinch in a browser) zooms it about the pointer (1/32 to 64 times; the header shows the
  zoom); from then on it keeps that view, moving with its panel, until **Fit** or another
  entity shown fits it again. A fit also stays while what is drawn changes by a pixel or
  two (a caret, a counter's digits), so the view does not wobble. It is the
  application's subtree drawn again into the Inspector's window after the Inspector's
  own scene (`drawSubtree`, below), with its current layout, so an edit shows there in
  the same frame as in the application. The clips of its ancestors are left out (a
  scrolled-away row shows whole), and so are a modal's backdrop and popups that belong to
  it but live elsewhere. What is in front in the application (by layer, stacking context,
  z and scene order) is in front here too. The panel says "Nothing selected",
  "Hidden" or "Draws nothing" when there is nothing to draw.
- **Editing templates:** the *Templates* tab lists the application's [templates](#templates)
  with their entities (`title: Text "Card"`: the part's name first; `<Button>`: an instance
  of another template), next to the entity tree and edited like it: select an entity and
  change its components in the detail panel, drag, use the menu and the keys. Every
  instance follows in the same frame, and every edit is an undo step.
  - Buttons: **New** (an empty template), **New variant** (below), **Save**
    (`saveTemplate`: to its file, a new template to a file named after it in the first
    watched folder). A dot after the name: changed since it was saved, and **Save** stands out
    while that is the selected one. When saving would
    lose something (comments, what files cannot hold) it says what, and **Save anyway**
    does it. When it is a change to an entity without a part name, **Name parts** gives it one
    (`deleteFile`, `box`: after its text or what it is) in the template it comes from, as one
    undo step, and saves both. A template made in code has no file to keep the name in: add the
    `Part` in the code. **Save all** writes every template with a dot, but none that would lose
    something: it names those and why, to be saved one by one. The field below renames the selected template (code that calls
    `findTemplate("Old")` has to follow). **Duplicate** and **Delete** are in the menu and on the keys, as
    for entities; a template is not deleted while another uses it or is a variant of it, and its
    instances stay as plain entities, its file as it is.
  - **[Template groups](#template-groups-other-versions-for-a-theme):** a section below the
    buttons, folded until there are groups (their number is in its title). Its list chooses the group that the row under it is for; **New group** makes one. The row:
    its name (Enter renames it), **Enabled** (as `enableTemplateGroup` would; *by theme*: the
    theme in use enables it already), its **Priority**, and two ways to give it a version of
    the selected template: **Add version** makes a variant of the regular one, which follows
    it except for what you change, **Add copy** one that is built another way and follows
    nothing. Versions are listed as `Medieval / Button`, with *(shown)* while instances are
    made from them. What keeps versions from being shown is said below the row. Deleting a
    version brings the regular one back. All of it are undo steps.
    With a version selected, **Selected version is for Medieval** says whether it is one for
    the chosen group: tick it to share a version between groups, take the tick away for one
    group less (one has to stay). The groups are saved in the files of their versions, so one
    made here is there again in the next run once a version is saved; after renaming a group
    its versions are unsaved. Priority and Enabled are the program's and not in the files.
  - **Where a template is used:** with a template selected (its root), foldable lists above
    its components say it. **Variants**: those of variants are indented below them, each with
    the number of its own instances. **Used in templates**: the templates that hold an
    instance of it themselves; what a variant has from its base, or a template from another
    one inside it, is not listed again. **Instances**: those in the application, folded at
    first, with the entity each is in; an instance that came with another template's is not
    among them (see *Used in templates*). A click on a variant or a template, or Enter, selects
    it; the arrow keys only go through the list. A click on an **instance**, or going to it with
    the arrow keys, leaves the template selected: the instance is outlined in the application,
    with the handles to change it there. A double click, or Enter, selects it in the Inspector.
    A long list scrolls by itself.
  - **An instance** selected in the application or the entity tree says which template it
    is from in the detail panel. The names of fields it has a value of its own for (an
    override) are highlighted, with **Revert** and **Apply** beside them and **Revert all** and
    **Apply all** above;
    components the template lacks say *added here*. Edits there change this instance only;
    **Edit template** goes to the template's entity.
  - **Apply** [gives a change to the template](#apply-to-template-a-change-becomes-the-templates)
    it was made against, a variant's to its base, and the other instances follow. It is there
    wherever **Revert** is: beside a field, for the whole entity, and in the list of changes
    (below) for each row and for all. Each click is one undo step. A dimmed **Apply** says in
    its tooltip why that change stays the instance's own; a click says so above the
    components. The template is unsaved then, like after an edit: the line about it says so, and
    **Save** beside that writes its file, as the button in the *Templates* tab does.
  - **Make template** (menu) turns an entity with what is in it into a template, whose
    first instance it becomes; it keeps its event handlers and state. The template is named
    after it (its name, its part's name, or what it is). **Add instance** puts an instance
    of a template into the selected entity, also into another template's.
  - **Composing [variants](#variants-a-template-based-on-another):** **New variant** (the
    button, or the menu of a template) makes one of the selected template and puts the focus
    on its name. **Make variant** (the menu of an instance in the application) turns what was
    changed, added and deleted in that instance into a variant whose first instance it
    becomes: try it out in the real screen, then keep it. **Duplicate** of a variant is
    another variant of the same base. A variant is listed after its base as
    `Danger : Button` and edited like any template: change values, add children or
    instances, drag what you added and what the base has where it should be, delete what it should
    leave out. In its rows, and in those of instances inside templates, what is as in the
    base is dimmed, what differs is highlighted, and `+` marks what was added. **Edit base**
    goes to the same entity of the base.
  - **Changes to Card (4)**, above the components when the root of a variant or an instance is
    selected, lists everything it does differently: a field with its value (`164 px`, `End`, a
    color with its swatch; only lists are JSON), `+` for added and
    `−` for removed components and entities, and what was moved (`title: moved into box, before
    label`). **Revert**, **Remove**, **Restore** or **Put back** takes one of
    them back, **Revert all** all in one undo step; **Apply** and **Apply all**
    give them to the template instead; a click on a row selects the
    entity. An entity inside an instance that lacks something or was moved shows only that (*Not here,
    unlike in Card*).
  - What a variant or a nested instance has from its template can be moved like anything else (drags,
    Alt+arrows, Cut and Paste) and keeps that place from then on. It cannot leave the
    variant or the instance: such a drop is refused with a note.
  - Entities can be copied between the scene and a template, not moved. No template gets
    into itself.
  - For a template the **render view** shows an instance made for it: clicks in it select
    the template's entities, and the handles change the template: all its instances
    follow while you drag, Escape puts them back, and the drag is one undo step. It is as large as its content (a root that grows has no container to fill
    here), and each template is fitted anew. It lives in the application's world, outside its scene, so the application's own
    queries can meet it (`BehaviorsOff` on its parent, `plum-dev-preview`); its behaviors
    do not run, and `Persist`, `NativeWindow` and `Modal` are taken off it.
  - What keeps a template's [behaviors](#behaviors) from running (a missing part) is said
    above its components.
- **Theme:** the application's named themes ([`Themes`](#themes)) and the values of the shown
  one. The list switches the application's theme; **New** adds a copy of the shown theme and
  shows it, **Delete** removes it, and the name field renames it. Below: every color role (a
  click on its swatch opens a picker), the corner radii and the text sizes (for widgets made
  afterwards). The application follows in the same frame, and every change is an undo step.
  - A theme the application set itself (`world.set<Theme>`) that is none of the named ones is
    shown as *The application's own*: it can be edited, and typing a name adds it to the list.
  - Changes last until the application ends, unless it calls `keepThemes`. **Copy C++** puts
    the theme on the clipboard as code (needs `DevToolsConfig::clipboard`).
  - **Template groups it enables** lists the application's
    [template groups](#template-groups-other-versions-for-a-theme): the ticked ones are shown
    while the theme is used. **Copy C++** has them too. A name the theme has that is no group
    is listed as such, to be taken out. They need a theme with a name.
  - The Inspector itself keeps the dark theme, so it stays readable.
- **Assets:** the files below the application's asset root (`assetRoot(world)`: the root of
  the caches given to `registerImageAssets` / `registerFontAssets`; the tree's tooltip
  names it) as a tree, folders first, without hidden files (names starting with a dot). An
  icon tells by the extension what a file is: an image, a font, a sound (WAV, OGG, MP3, FLAC,
  Opus, M4A, AAC, AIFF) or something else. The field above the tree filters: it lists the
  files and folders with that text in their path (either case), in all folders, with the
  folders that lead to them (the first 10,000 entries are searched, linked folders not).
  *Copy path* in a row's right-click menu puts the path on the clipboard as
  `ImageVisual::path` or `TextVisual::fontPath` take it (needs `DevToolsConfig::clipboard`).
  Below it a preview of the selected file, with its path as `ImageVisual::path` or
  `TextVisual::fontPath` take it and its size:
  - an **image** (PNG, JPEG, TGA, BMP), fitted into the pane (enlarged at most 16 times)
    over checkered squares that show where it is translucent; `name.png` and `name@2x.png`
    are one row, and the preview tells the size of both;
  - a **font** (TTF, OTF) as sample lines of 12 to 56 px in a script it has (Latin, Hebrew,
    Arabic, Greek, Cyrillic, Japanese, Chinese or Korean; for any other font, such as one of icons,
    the first characters it has), or the text typed into the field above them;
  - a **text** (any file that is UTF-8: `.txt`, `.plum`, `.json`...), its first 200 lines or
    16 KB;
  - other files have no preview, and a file that cannot be read says so.

  A file that changes on the disk is previewed anew; one the application holds changes there
  too when it follows its files
  ([`watchAssets`](#changing-images-and-fonts-while-the-application-runs)).

  **Drag a file** out of the tree to use it; a label at the pointer says what letting it go
  does, and every drop is an undo step:
  - an image onto *Details*: the selected entity's image (`ImageVisual`, added or changed; an
    image shown in its own size takes the new one's);
  - an image onto *Render*: a new child of what is outlined there, the nearest container
    around the pointer (which lays it out) or else the shown entity (then it is where it was
    dropped). It is selected, and the Assets tab stays in front;
  - a font onto *Details* or onto a text in *Render*: that text's font.

  With a template selected the template gets it, and with it every instance. Panels torn off
  into other windows than the Assets panel's take no drops.

  Folders are read when they are opened and again at most once a second while frames are
  drawn, so new files show up (at the latest when the pointer moves over the window) and a
  previewed file that changed is loaded again. Previews go through the application's
  caches: an image or font the application itself holds shows as the application loaded
  it, also after its file changed. A program without `registerImageAssets()` has no image cache:
  its images are listed, and a note instead of the preview says why. On the web the tree shows the preloaded files.
- **On the web** (no OS windows) the Inspector is a window inside the page on
  `kDevLayer`, in front of the application; it can be dragged and closed like other
  in-page windows. The two worlds share the page's input: the Inspector gets the pointer
  while it is over it or while a press that began on it is held (the application then sees
  the pointer over nothing, without buttons or wheel, so nothing under the Inspector is
  hovered or clicked), and the keys after a press on it, until a press elsewhere. The
  toggle key works whichever has the keys. The web preset
  builds dev tools for now; the release preset and `nix build` do not. Browsers may keep
  F12 for their own developer tools when the user presses it (Chrome on Windows and
  Linux): offer another way too (the sandbox has a switch) or pick another `toggleKey`.

### Reflection: fields by name

`ecs/reflection.hpp` (in `Plum::ui_core`, every build) describes the engine's components field
by field (flecs meta), so tools read and write any field by name without knowing its C++
type: the Inspector's component editor, and later templates and undo. Values travel as JSON
text. The Inspector calls `registerReflection` for the application's world when dev mode
first turns on; a world that never calls it carries no descriptions.

```cpp
plum::registerReflection(world);
plum::readField<plum::BoxVisual>(box, "size");             // {"x":40, "y":20}
plum::writeField<plum::BoxVisual>(box, "size.x", "60");     // dotted paths reach into members
plum::writeField<plum::LayoutItem>(box, "width", R"({"kind":"Fixed", "value":120})");

// An application component for the Inspector: without this it shows by name and size only.
plum::reflect<Health>(world).member(&Health::value, "value").member(&Health::label, "label");
// With a group, its Add component list shows it under that caption.
plum::reflect<Score>(world, plum::ComponentRole::Editable, "Gameplay").member(&Score::points, "points");
```

| Function | Meaning |
|---|---|
| `registerReflection(world)` | Describes the engine's components (of [the parts the program links](#only-what-a-program-needs)) and the value types in them; once per world (a second call does nothing). |
| `componentRole(component)` | `Editable` (set by the application; shown and edited), `Computed` (written by the engine, such as `LayoutRect`, `WorldTransform2D`, `Hovered`: shown, not edited), `Internal` (widget parts and state, singletons: not shown), `Event`, `Value` (a type of fields such as `SizeRule`); `nullopt` for undescribed components. Stored as a `Reflection{role, group}` component on the component's entity. |
| `fieldsOf(component)` | The described members (`FieldInfo{name, type}`), in declaration order. |
| `readField(entity, component, path)` | The field as JSON; `path` is a member, dotted for members of members, or empty for the whole component. `nullopt` when the entity lacks the component or the path names no described field. |
| `writeField(entity, component, path, json)` | Writes an editable component's field. An object may name some members only (members the type no longer has are skipped). Nothing changes when the JSON does not fit. Applies the engine's rules: the component counts as set (observers such as asset loading and widget updates see it) and its layout root is laid out again. Typed forms `readField<C>(entity, path)`, `writeField<C>(...)`. |
| `reflect<C>(world, role = Editable, group = "")` | Gives an application component its role (and a group, see below) and returns the flecs builder to describe its members with `.member(&C::field, "name")`. |
| `componentGroup(component)`, `engineComponentGroups()` | What a component is for (`Reflection::group`; empty when none): tools list components by it, the engine's groups (`engineComponentGroups()`, in listing order) first. Every editable engine component is in one. |
| `markColors(type, {"member", ...})`, `isColorMember(type, member)` | Marks members of a described type (`vec4` in straight RGBA, or optionals of them) as colors, kept as `ColorMembers{names}` on the type's entity: tools offer a color picker for them. The engine's are marked (`BoxVisual::color`, `InteractiveColors::hovered`, `Stroke::color`...). |
| `reflectOptional<T>(world)`, `reflectVector<T>(world)` | Describe `std::optional<T>` and `std::vector<T>` of a described `T` for use in members. An optional's type entity carries `OptionalType{value}` (the type of its value), which tells tools an optional from a list. |

- **JSON forms:** numbers and `true`/`false`; vectors `{"x":1, "y":2}` (and `z`, `w`);
  enums by name (`"Row"`); strings; `std::optional` as a list of zero or one values
  (`[]`, `["Center"]`); lists as lists; entities by their path (`"window.title"`);
  infinity as `"Inf"`.
- **Left out:** the engine's bookkeeping inside components (a dropdown's open state, a text
  field's editor) and types JSON cannot carry: callbacks, image and font handles (their
  components keep a path field: `ImageVisual::path`, `TextVisual::fontPath`), `Path`.
  A text field's text is not a field yet.

## Testing a UI

`plum/testing/ui_test.hpp` (`Plum::testing`, which a test links beside `Plum::plum`;
[experimental](#what-stays-compatible)). `plum::testing::UiTest` is a world with a `UiSystem` and a root,
without a window or a GPU. A test builds the UI in it as the program does, uses it as a person would, and
checks what is there. It works with any test framework, or none:

```cpp
plum::testing::UiTest test;
buildScene(test.root());
test.click("Add one");
EXPECT_TRUE(test.shows("Clicked 1 times"));
```

Things are found by their accessible names (see [`Accessible`](#accessible)): the text of a button or label,
or `Accessible::name`. So a test also shows what a screen reader can tell apart. Tests of
[a widget of your own](#testing-widgets) can use its entities instead.

| Function | Meaning |
|---|---|
| `root()`, `world()`, `ui()` | The entity to build the UI in, its world, its `UiSystem` (for services: settings, fakes of your own). |
| `find(name, role)`, `shows(name, role)` | The first visible entity of that name, invalid when there is none; whether there is one. `role` (`AccessRole`) tells a button from a label of the same name. |
| `click(name, role)`, `click(entity)`, `click(point)` | Presses and releases the pointer in its middle (`center(entity)`: turned and scaled as it is drawn); what lies over it gets the click. Throws `std::runtime_error` when it is not there or hidden; for a name, with a list of what there is. |
| `type(text)`, `press(key, modifiers)` | Text and keys for what has the focus. `Key::Tab` moves it. |
| `focused()`, `focusedName()` | What has the focus, invalid when nothing has; its name, empty when nothing has. |
| `wait(seconds)` | Lets time pass, 60 frames a second, without waiting for it: for animations, tooltips and key repeat. Before a click on something that is moving (`LayoutTransition`), let it arrive. |
| `frame(count)` | Updates and draws that many times. |
| `movePointer(point)`, `pointerDown()`, `pointerUp()` | A frame each: for drags and for what happens under the pointer. |
| `accessNode(entity)`, `request(entity, action, number)` | What screen readers were told about it in the last frame, `nullopt` when it is no node of its own; asks for an `AccessAction` as one does (a frame). |
| `renderer()` | What the last frame drew: `boxes`, `texts`, `images`, `materials`. There are no pixels. |
| `describe()` | What is there, a line each, to print when a test fails. |

`click`, `type`, `press` and what looks up a name run the frames a change needs to show. Nothing here may be
called from event handlers.

`UiTestConfig{size, assets, font}`: the window's size (800 x 600 logical pixels); the folder of images and
fonts, without which none are loaded; and the default font in it, without which texts have no size. A test
of what fits where needs both: `UiTest{{.assets = plum::programDirectory() / PLUM_APP_ASSETS_DIR, .font =
"fonts/Inter-Regular.ttf"}}`, and `plum_add_assets` for the test in `CMakeLists.txt`.

`TestRenderer` (`plum/testing/test_renderer.hpp`) is the `IRenderer` behind it, for programs that run the UI
by hand. A whole test program: `examples/tasks/todo_test.cpp`; the tutorial's lesson 22 explains it.

## Pitfalls

- **Opening or closing windows from event handlers: use `afterEvents`.** flecs (4.2)
  delivers an event while it walks its lists of observers and the storage of the entity
  the event is on. Inside a handler, do not create observers for the same event (building
  a dialog with buttons from a button's `Click`) and do not delete an ancestor of the
  entity the event is on (closing a window from its own button): both crash. So does
  deleting the entity itself through a captured handle; `self.destruct()` with the
  handler's `self` parameter is fine. Queue such
  work with `plum::afterEvents(world, [=] { ... })` (`ecs/after_events.hpp`);
  `UiSystem::update` runs the queue at its end, outside every handler (by hand:
  `runAfterEvents(world)`). Setting components, adding tags such as `Hidden`, and changes
  through the handler's own `self` parameter are safe without it. An action may use `self`
  too, but what it changes through it is applied only when the action ends; capture the
  entity from outside the handler if the same action goes on without it. See the recipe
  [A modal dialog](#a-modal-dialog).
- **Changing what layout reads between `ui.update()` and `ui.draw()` shows one frame
  late.** Do it in an event handler or an `Animated` callback (see
  [When a change shows](#the-frame-loop)). One exception: a handler that the frame's
  steps run without any input in that frame (`FocusGained` after `requestFocus` from
  code) is also laid out only at the start of the next frame, because `ui.update()`
  checks for changes after the events only when the frame had input.
- **Register before use.** Call the `register*Components` functions before creating
  entities with those components; `registerTextFieldComponents` must come before any
  `TextField` is added.
- **Laid-out children need no `LayoutItem`.** Code that looks for a container's laid-out
  children with `has<LayoutItem>()` misses the ones without an explicit one (and finds
  nothing in a list built without them); use `plum::isLayoutItem(child)`, which also
  skips `Floating` overlays such as scrollbar tracks.
- **Lifetimes.** Handles release GPU resources through the renderer: keep them (and the
  flecs world) inside the injector's lifetime. Components hold their fonts and images;
  for immediate-mode `drawText`, a bare `FontId` does not keep a font alive, so hold the
  `FontHandle`.
- **A layout root without a `LayoutItem` fills the window.** A container outside any
  container (or `Floating` inside one) is a layout root, and without a `LayoutItem` it is
  exactly the available size: the whole window. For a box that fits its content (a
  floating tag, a plug), give it `LayoutItem{}` (fit), as `makeWindow` does.
- **`z` is not inherited.** `DrawOrder` orders an entity's own visuals only; its children
  keep z 0 unless they have their own. A parent at z 2 therefore draws over its own
  children. To lift a whole subtree, give each child at least the parent's z, or make the
  parent a `StackingContext` (which draws as one unit, but also blocks the pointer behind
  its area).
- **Scene order breaks ties only within one kind of visual.** At equal layer and `z`,
  boxes and strokes draw before text, text before path fills, path fills before images,
  whatever order the entities were created in: a highlight box made after a filled path
  ends up under it. Give overlapping visuals of different kinds rising `z` values (see
  [`DrawOrder`](#draworder)).
- **Laid-out entities ignore their visual's size and pivot**; set sizes through
  `LayoutItem`. Text fields are sized by placeholder and `rows`, not by their text.
- **What cannot shrink overflows.** Text and images keep their size, and `fixed` sizes
  need a `minSize` to shrink; if the minimums do not fit, the row overflows.
- **Scroll containers need a fixed or grow size**; with `fit` they just grow.
- **Scroll containers have two extra children** (`ScrollbarTrack`); code that walks
  children should skip them.
- **Overlays you draw yourself** (highlights) are not clipped by scroll containers unless
  you pass `visibleClip(entity)` as their `clip`. Better: make them child entities, like
  the focus ring, and they clip and stack with their parent.
- **Children you did not create:** besides scrollbar tracks, `entity.observe<E>()` adds the
  observer as a child entity, the focus ring is a child of the focused entity, sliders
  get a knob child, and dropdowns a label and an arrow (their open popup hangs under the
  scene's top entity). Code that walks children should look for what it needs (e.g.
  `LayoutItem`) rather than count them.
- **The middle button** clicks (`MiddleClick`): of the engine's widgets only closable tabs
  use it. Its state (`PointerState::middleDown`) and changes (`middleEvents`) are free for
  panning a canvas.
- **Button changes are events, the position is a sample.** `PointerState::buttonEvents`
  lists every primary-button change of the last poll with the pointer position at that
  moment; `PointerInteraction` and `ScrollInteraction` replay them in order, so a click
  shorter than a frame still clicks and presses/releases act where they happened.
  `position` and `primaryDown` are the state at the end of the poll. If you handle buttons
  yourself, iterate `buttonTransitions(pointerState, wasDown)` (it also covers hand-built
  states without events) and pick presses at the event position (or `pressPoint()`).
- **A finger is the primary button** in what `IWindow::pointer()` reports, with `touch` set; which
  presses are swipes only `UiSystem` finds out. Code that reads the window's pointer itself sees
  a press for a swipe, too. A release with `cancelled` set (the system took the finger away) is
  not a click.
- **Dragged laid-out items go back into their slot** when the drag ends (layout places
  them again). To move one for good, reorder it (`placeBefore`/`placeAfter`) or take it
  out of the layout.
- **`DrawOrder` is per entity:** raising a parent's z does not raise its children. To keep
  a panel and its children together in front of or behind other panels, make the panel a
  `StackingContext` (z values then only matter inside it; nested contexts draw over all of
  their parent's own content).
- **Overlays need the window's order:** draw them with `effectiveDrawOrder(entity)` (its
  `stack` too), or they sort as if outside any window.
- **Component pointers do not survive structural changes:** adding or removing a
  component or tag (also inside observers you trigger) moves the entity to another flecs
  table; re-read components afterwards or copy them first.
- **Web stack size:** the engine links web programs with a 1 MiB stack
  (`-sSTACK_SIZE=1MB` from `plum_core`); Emscripten's 64 KiB default overflowed, which in
  release builds shows up as heap corruption (e.g. a crash in `malloc`), not a clear error.
- **Events are entity-local** (see Events).

## Keeping this guide current

Every change to a public header, component, event, service or the frame loop updates this
guide in the same commit. The recipes are examples like the others (below); their behavior
is tested in `tests/docs_examples_test.cpp`, which builds them by name
(`plum::guide::example("recipe-...")`).

**Pictures.** Each `<!-- guide-example: name -->` block shows the code between
`// guide:begin name` and `// guide:end` in `docs/examples/guide_examples.cpp` and its
picture `docs/images/name.png`. After changing an example, or anything that changes how
they look, run

    ./build/debug/docs/examples/guide_images

(it needs a GPU and a window system, like the sandbox; the window stays hidden): it renders
every example, writes the pictures (cropped, compressed, at the screen's pixel density) and
copies the code into the guide. `tests/guide_examples_test.cpp` fails when the guide's code
and the examples differ, a picture is missing, or an example does not build and lay out.
The Inspector's clip in `README.md` is made by a program too, `docs/examples/inspector_clip.cpp`: it
runs a small application, moves the pointer through a script and stops with an error when a step does
not do what its caption says. After changing how the Inspector looks or works, run

    cmake --build --preset debug --target inspector_clip && tools/inspector-clip.sh

(it needs a GPU, and gets ffmpeg from nixpkgs when there is none). It writes
`inspector.webp`, for the README, and `inspector.mp4`, for posts, to `build/inspector-clip`. Look at
them, then `tools/inspector-clip.sh --publish` puts the first on the branch `media`, where the README
shows it from. That branch has a single commit, which is replaced: do not commit the clip elsewhere.

New example: a function in `guide_examples.cpp` with the markers, an entry in `examples()`,
and an empty block where it belongs in the guide
(`<!-- guide-example: name -->` + `<!-- /guide-example -->`).
New or changed components keep the reference's format: a `####` heading with the name, a
line with the kind and header, a short description, and a table with each field's type,
default and meaning (engine-maintained fields under **State**).
