# Engine

Cross-platform 2D engine. Stack: C++26, nix, CMake, bgfx, GLFW, glm, flecs, Tracy, Fruit, gtest.

## Build

    nix develop
    cmake --preset debug
    cmake --build --preset debug
    ctest --preset debug
    ./build/debug/sandbox/sandbox

Or without a dev shell: `nix run` (builds and runs the tests, then the sandbox).

## Layout

    engine/core      profiling macros, shared deps (glm, Fruit), C++26 requirement
    engine/platform  IWindow + GLFW implementation
    engine/render    IRenderer + bgfx implementation
    engine/ecs       flecs components
    engine/app       Application main loop (depends on interfaces only)
    sandbox          composition root: wires implementations with Fruit
    tests            gtest/gmock; mocks replace the window and renderer

## Dependencies from outside nixpkgs

Fruit and bgfx.cmake are non-flake inputs in `flake.nix`, pinned by `flake.lock`.
Fruit is built by `nix/fruit.nix` with the same GCC 16 stdenv as the engine.
Build it alone with `nix build .#fruit`.
