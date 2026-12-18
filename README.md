# Engine

User guide (components, frame loop, recipes): [docs/GUIDE.md](docs/GUIDE.md).

Cross-platform 2D engine. Stack: C++26, nix, CMake, bgfx, GLFW, glm, flecs, Tracy, Fruit, gtest.

## Build

    mkdir -p .nix-profiles && nix develop --profile .nix-profiles/dev   # a GC root for the shell
    cmake --preset debug
    cmake --build --preset debug
    ctest --preset debug
    ./build/debug/sandbox/sandbox
    ./build/debug/examples/calculator/calculator   # a small complete app in one file
    ./build/debug/examples/clock/clock             # another: an analog clock

Or without a dev shell: `nix run` (builds and runs the tests, then the sandbox).

## Layout

    engine/core      profiling macros, shared deps (glm, Fruit), C++26 requirement
    engine/platform  IWindow + GLFW implementation
    engine/render    IRenderer + bgfx implementation
    engine/ecs       flecs components
    engine/app       Application main loop (depends on interfaces only)
    sandbox          composition root: wires implementations with Fruit
    examples         small complete programs (calculator, clock)
    tests            gtest/gmock; mocks replace the window and renderer

## Dependencies from outside nixpkgs

Fruit, flecs and bgfx (via bgfx.cmake, plus bx/bimg/bgfx sources) are non-flake inputs
in `flake.nix`, pinned by `flake.lock`. `nix/*.nix` builds them with the same stdenv as
the engine (GCC 16 on Linux, clang 22 on Apple Silicon macOS). Build one alone with `nix build .#fruit`, `.#flecs` or `.#bgfx`.
