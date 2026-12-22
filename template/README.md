# My PLUM application

A starting point for an application built on the [PLUM](https://github.com/OneBit74/plum)
engine (C++26, ECS UI, GPU rendering). It opens a window with a title, a counter and a
button; replace the scene in `main.cpp` with your own.

| File | What it is |
|---|---|
| `main.cpp` | The services (window, renderer, fonts), the scene and the frame loop |
| `CMakeLists.txt` | `find_package(Plum)` and one executable |
| `CMakePresets.json` | `debug` and `release` presets (Ninja, `build/<preset>`) |
| `flake.nix` | Dev shell and nix package; takes PLUM as a flake input |
| `assets/` | The default font (Inter, OFL, see `assets/fonts/LICENSE.txt`) |

## Getting started

Copy this directory (or, from an empty directory, `nix flake init -t github:OneBit74/plum`),
then:

    git init && git add .                  # flakes only see files git knows
    nix develop --profile .nix-profiles/dev   # a shell with the compiler and every dependency
    cmake --preset debug
    cmake --build --preset debug
    ./build/debug/my_app

`--profile` makes the shell a garbage-collection root, so `nix-collect-garbage` cannot delete
its packages in the middle of a build. After changing `flake.nix` or updating PLUM, refresh it
with the same command.

Without a dev shell: `nix run` builds and runs the packaged program (`nix build` leaves it in
`result/`).

## Renaming the project

Replace `my_app` / `my-app` / `My app` in `CMakeLists.txt` (project, target, `MY_APP_ASSETS_DIR`,
install paths), `flake.nix` (`pname`, `my_app` in the program paths, the assets path) and the
window title in `main.cpp`.

## Updating PLUM

PLUM is the flake input `plum` (pinned in `flake.lock`): `nix flake update plum`. To work on
PLUM and your project together, point the input at your checkout:

    nix develop --override-input plum path:../plum

(use `git+file:../plum` for a checkout with a `build/` directory, which `path:` would copy.)

## Without nix

The project needs only PLUM's CMake package and the libraries it was built with:

    cmake -S . -B build -DCMAKE_PREFIX_PATH=<prefix with PLUM and its dependencies>

PLUM's user guide, section "Using PLUM from another project", lists them. Your code needs a
C++26 compiler; on macOS with nix's clang the CMake file already turns off module scanning.

For Windows, use PLUM's Windows package and its toolchain file (PLUM's user guide, "Windows
(cross-compiled)"); `assets/` is then copied next to `my_app.exe`.

## Things to know

- **The scene is flecs entities**, built with `plum::spawn(parent, components...)`, widgets
  from `plum/ecs/widgets.hpp` (`makeButton`, `makeLabel`, ...). Fruit (dependency injection)
  provides only services, not entities. The PLUM user guide (`docs/GUIDE.md` in the engine)
  has recipes for everything: layout, text fields, scrolling, animation, state, dialogs.
- **Observers run as `const`**: a lambda passed to `observe<...>` cannot be `mutable`; keep
  changing state in a `std::shared_ptr`, a flecs component or a `State`.
- **Dev mode**: `plum::dev::install(ui, {...})` (see the guide) gives an Inspector on F12.
- **Assets**: `MY_APP_ASSETS_DIR` is compiled in. In the build tree it points at `assets/`;
  the nix package points it at the installed copy (`share/my_app/assets`).
- **The web (Emscripten) build** is not set up here; it needs PLUM's web package and your own
  `--preload-file` and shell page (see the guide, "Using PLUM from another project").
