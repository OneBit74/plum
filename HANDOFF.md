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
| Rendering | bgfx (via bgfx.cmake, includes shaderc) |
| Windowing | GLFW 3.4 |
| Math | glm |
| ECS | flecs (v4 API) |
| Profiling | Tracy |
| Module composition | Google Fruit (dependency injection) |
| Tests | gtest / gmock |
| Text rendering | **Slug algorithm** (GPU Bezier-curve text), not an MSDF atlas |

Fruit is **not in nixpkgs**. `nix/fruit.nix` builds it from a pinned flake input (`github:google/fruit/v3.7.1`) using the same GCC 16 stdenv as the engine.

## Current state: scaffold exists, NEVER BUILT

The scaffold was written in an environment with no network, nix, or toolchain. **Nothing has been compiled or run.** Expect to fix build errors first.

Layout:

```
flake.nix              nix flake: dev shell, package, checks; inputs: nixpkgs-unstable, bgfx-cmake, fruit-src
nix/fruit.nix          Fruit package (FRUIT_USES_BOOST=OFF, tests off)
CMakeLists.txt         root; options ENGINE_BUILD_SANDBOX/TESTS/ENABLE_PROFILING/WARNINGS_AS_ERRORS
CMakePresets.json      presets: debug, release (Ninja, build/<preset>)
cmake/EngineTargets.cmake       warnings + engine_target_defaults()
cmake/EngineDependencies.cmake  find_package/pkg-config deps, bgfx.cmake via FetchContent
engine/core      INTERFACE lib: profiling.hpp macros, links glm + Fruit (+ Tracy), requires cxx_std_26
engine/platform  IWindow, WindowConfig, FramebufferSize, NativeWindowHandle; GLFW impl; Fruit component
engine/render    IRenderer; bgfx impl (clear color only); Fruit component
engine/ecs       INTERFACE lib: Transform2D component (flecs + glm)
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

## Step 1: get it building (do this before anything else)

1. `git init`, `git add .` (flakes only see tracked files), then `nix flake lock` and commit `flake.lock`.
2. `nix build .#fruit`, then `nix develop`, then `cmake --preset debug && cmake --build --preset debug && ctest --preset debug`.
3. Run `./build/debug/sandbox/sandbox`: expect a window with a dark clear color.

Known risks to check first:

- `gcc16Stdenv` may not exist in the pinned nixpkgs; the flake falls back to `gcc15Stdenv` with a warning.
- Fruit under GCC 16 with `-std=c++26` is untested. If its own build fails on warnings-as-errors, add `-DCMAKE_CXX_FLAGS=-Wno-error` to `nix/fruit.nix`.
- Verify the `v3.7.1` tag of google/fruit exists; otherwise pin another tag or commit.
- Verify nixpkgs attribute names: `flecs` (must be v4; the smoke test uses the v4 `get<T>()` returning a reference), `tracy` (must install a CMake package, else profiling silently disables), `glfw` (>= 3.4), `libx11`.
- bgfx.cmake target name `bgfx`, and whether the pinned bgfx supports `bgfx::init` fields used in `bgfx_renderer.cpp`.
- `cmake/EngineDependencies.cmake` falls back to `GIT_TAG master` for bgfx.cmake outside nix. Pin a release tag.
- GPU access outside NixOS may need nixGL or the host driver path (`LD_LIBRARY_PATH` already includes `/run/opengl-driver/lib`).

## Step 2: roadmap, in the owner's agreed order

1. **2D box batcher with transparency.**
   - Submit quads via bgfx transient vertex buffers (or instancing); keep submission order where blending is on.
   - Use premultiplied alpha; one bgfx view per layer in sequential mode; sort by layer, z, material.
   - Material = shader program + blend state + uniforms; break batches only on material change.
   - Add shader compilation to CMake with bgfx.cmake's shaderc helpers, embedding binaries per backend.
2. **ECS render system:** flecs components (`Transform2D`, `Sprite`/`Box`, `Text`) feed a system that builds a sorted draw list each frame. Rendering stays decoupled from the ECS.
3. **Slug text pipeline** (details below).
4. **Platform expansion:** macOS (needs Objective-C++ for the NSWindow handle), native Wayland (needs a `wl_egl_window` for bgfx), Windows, ARM, Emscripten/WebGL2. Add native CI runners for Mac and Windows; nix handles Linux. Tracy likely needs to be compiled out on the web.

### Slug text notes

- Lengyel dedicated the Slug patent to the public domain in March 2026 and published reference shaders on GitHub. The README says free use, with credit required if distributing software that uses them. Check the repo's license file for the exact attribution wording.
- No glyph atlas: each glyph is a quad; the pixel shader computes coverage from quadratic Bezier outlines.
- CPU builds two textures per font: a **curve texture** (4 x 16-bit float channels: x1, y1, x2, y2) and a **band texture** (lets each pixel test only nearby curves). Multiple fonts can share one texture pair; all text of a font batches together.
- Outlines: FreeType (decompose; convert CFF cubics to quadratics) or stb_truetype (TTF only). **Open question for the owner: FreeType vs stb_truetype** (unanswered). Shaping (HarfBuzz) comes later.
- The reference shaders are HLSL SM5 and use integer ops (`asuint`, bit shifts) and integer texture fetches. In bgfx these must work on every backend, so **treat WebGL2 as the web baseline (drop WebGL1)**, and check the pinned bgfx version's integer sampler support; use `#if BGFX_SHADER_LANGUAGE_*` branches where needed.
- For the orthographic 2D case, the reference's perspective-based dilation (inverse Jacobian) simplifies to scaling by pixel size.
- Output premultiplied-alpha coverage so text blends like boxes.
- Limits: no hinting (small text can look softer); outline glyphs only (no color emoji or bitmap fonts, which need a separate path).

## Out of scope for now

macOS, Windows, ARM, and web builds; HarfBuzz shaping; hinting; asset pipeline. Do not add them until Steps 1 and 2.1 to 2.3 work.
