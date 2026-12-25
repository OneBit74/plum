# PLUM

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="logo/name-dark.svg">
  <img src="logo/name-light.svg" height="128" alt="PLUM">
</picture>

**PLUM** (Portable Layout & UI Machine): one UI engine for desktop applications and games.

User guide (components, frame loop, recipes): [docs/GUIDE.md](docs/GUIDE.md).

Cross-platform 2D engine. Code lives in the `plum::` namespace, headers under `<plum/...>`, CMake targets `plum_*`, build options and environment variables `PLUM_*`. Stack: C++26, nix, CMake, bgfx, GLFW, glm, flecs, Tracy, Fruit, gtest.

## Why PLUM?

Desktop toolkits rarely fit into a game, and game UIs rarely make a good desktop program.
PLUM does both with one C++ library. You get what desktop users expect: tables, trees, docking,
menu bars, several native windows, undo, input methods and screen reader support. You also get
what games need: everything drawn on the GPU, custom shaders, gamepad navigation, animation, and
UI inside your own bgfx renderer or on a texture in the world. Text is drawn from its curves, so
it stays sharp at any size and angle. A table of 100,000 rows takes about 0.6 ms of CPU time per
frame while scrolling (Apple M4), and an idle program can stop drawing. The UI is plain
[flecs](https://github.com/SanderMertens/flecs) entities and components, so you extend it the way
you build it, and in development builds the Inspector (F12) lets you pick and edit elements while
the program runs. The same code builds for macOS, Linux, Windows and the browser.

How it compares:

- **Qt** is far more mature and has many more widgets. PLUM is smaller, its UI code needs
  no moc step, and its MPL-2.0 licence allows static linking in closed programs.
- **Dear ImGui** is quicker to drop in for debug tools. PLUM keeps its UI between frames, and adds
  layout, theming, animation and accessibility for the interface your users see.
- **Electron** gives you the web's ecosystem, and a copy of Chromium in every program. PLUM
  programs are native C++ without a browser engine, and still run in a browser as WebAssembly.
- **RmlUi** brings HTML and CSS to games. In PLUM the UI is typed C++, or template files that
  reload while you develop, and windows, file dialogs and screen readers are included.

PLUM is young: the API may still change before 1.0. macOS is the most tested platform; Windows and
Linux builds pass their tests but have seen little real hardware, and embedding, UI in textures and
custom shaders are marked [experimental](docs/GUIDE.md#what-stays-compatible).

## Build

    mkdir -p .nix-profiles && nix develop --profile .nix-profiles/dev   # a GC root for the shell
    cmake --preset debug
    cmake --build --preset debug
    ctest --preset debug
    ./build/debug/sandbox/sandbox
    ./build/debug/examples/calculator/calculator   # a small complete app in one file
    ./build/debug/examples/clock/clock             # another: an analog clock
    ./build/debug/examples/paint/paint             # a small paint program
    ./build/debug/examples/plum/plum_fruit         # a plum drawn from boxes and paths
    ./build/debug/examples/todo/todo               # the to-do list the tutorial builds
    ./build/debug/tutorial/tutorial                # the tutorial, for those new to UI programming

Or without a dev shell: `nix run` (builds and runs the tests, then the sandbox).

A new project: copy `template/` (or `nix flake init -t github:OneBit74/plum`).

## Layout

    plum/core        profiling macros, shared deps (glm, Fruit), C++26 requirement
    plum/platform    IWindow + GLFW implementation
    plum/render      IRenderer + bgfx implementation
    plum/ecs         flecs components
    plum/app         Application main loop (depends on interfaces only)
    sandbox          composition root: wires implementations with Fruit
    examples         small complete programs (calculator, clock, paint, plum)
    template         a project to copy for a new application using PLUM
    tests            gtest/gmock; mocks replace the window and renderer

## Dependencies from outside nixpkgs

Fruit, flecs and bgfx (via bgfx.cmake, plus bx/bimg/bgfx sources) are non-flake inputs
in `flake.nix`, pinned by `flake.lock`. `nix/*.nix` builds them with the same stdenv as
the engine (GCC 16 on Linux, clang 22 on Apple Silicon macOS). Build one alone with `nix build .#fruit`, `.#flecs` or `.#bgfx`.

## License

PLUM is licensed under the [Mozilla Public License 2.0](LICENSE) (MPL-2.0), except where
listed below. You can use it in open and closed programs, linked statically or not. If you
give a program away, tell its users where to get the source of the PLUM files in it, and
publish the changes you made to those files under the MPL. Your own files stay yours.

Code meant to be copied is under [MIT-0](licenses/MIT-0.txt) instead, which asks for nothing,
not even a credit: `template/`, `examples/`, `sandbox/`, `tutorial/`, `docs/examples/` and the code shown
in the guide (`docs/GUIDE.md`).

PLUM's logo (`logo/`) is reserved. Show it to refer to PLUM, but do not use it for your own work:
[logo/LICENSE.md](logo/LICENSE.md).

Fonts, the Slug shader code and the libraries PLUM links have their own licences:
[THIRD_PARTY.md](THIRD_PARTY.md).

Copyright (c) 2026 Alexander Jung
