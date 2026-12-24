# PLUM

**PLUM** (Portable Layout & UI Machine): one UI engine for desktop applications and games.

User guide (components, frame loop, recipes): [docs/GUIDE.md](docs/GUIDE.md).

Cross-platform 2D engine. Code lives in the `plum::` namespace, headers under `<plum/...>`, CMake targets `plum_*`, build options and environment variables `PLUM_*`. Stack: C++26, nix, CMake, bgfx, GLFW, glm, flecs, Tracy, Fruit, gtest.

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
not even a credit: `template/`, `examples/`, `sandbox/`, `docs/examples/` and the code shown
in the guide (`docs/GUIDE.md`).

Fonts, the Slug shader code and the libraries PLUM links have their own licences:
[THIRD_PARTY.md](THIRD_PARTY.md).

Copyright (c) 2026 Alexander Jung
