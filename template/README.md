# My PLUM application

A starting point for an application built on the [PLUM](https://github.com/OneBit74/plum)
engine (C++26, ECS UI, GPU rendering). It opens a window with a title, a counter and a
button; replace the scene in `main.cpp` with your own. How the counter looks is a template
file, what it does is code.

| File | What it is |
|---|---|
| `main.cpp` | The services (window, renderer, fonts), the counter's behavior, the scene and the frame loop |
| `templates/` | Template files (`*.plum`), compiled into the program: `counter.plum` |
| `CMakeLists.txt` | One executable with its templates, assets and packages |
| `CMakePresets.json` | `debug` and `release` presets (Ninja, `build/<preset>`) |
| `flake.nix` | Dev shell (PLUM with dev tools) and nix package (without); takes PLUM as a flake input |
| `icon/` | The program's icon (`plum_program`): a stand-in, put your own there |
| `assets/` | The default font (Inter, OFL, see `assets/fonts/LICENSE.txt`) |

## Getting started

Copy this directory (or, from an empty directory, `nix flake init -t github:OneBit74/plum/release`),
then:

    git init && git add .                  # flakes only see files git knows
    mkdir -p .nix-profiles
    nix develop --profile .nix-profiles/dev   # a shell with the compiler and every dependency
    cmake --preset debug
    cmake --build --preset debug
    ./build/debug/my_app

`--profile` makes the shell a garbage-collection root, so `nix-collect-garbage` cannot delete
its packages in the middle of a build. After changing `flake.nix` or updating PLUM, refresh it
with the same command.

The first time, this downloads PLUM and its libraries if you set up the binary cache (below), and
compiles them otherwise. The dev shell prints a tip while the cache is not set up; if you do without it
on purpose, delete the tip from `shellHook` in `flake.nix`.

Without a dev shell: `nix run` builds and runs the packaged program (`nix build` leaves it in
`result/`).

### PLUM's binary cache

`https://plum.cachix.org` has PLUM and its libraries compiled for Linux (x86_64, ARM) and macOS (Apple
Silicon). To use it, add this to `/etc/nix/nix.conf` (Determinate Nix: `/etc/nix/nix.custom.conf`)
and restart the Nix daemon or the computer:

    extra-substituters = https://plum.cachix.org
    extra-trusted-public-keys = plum.cachix.org-1:7e1eApCBvptKCvZYuOb2WDrq57neAoZ/k6353MpPF/s=

On NixOS, in `configuration.nix`:

    nix.settings.extra-substituters = [ "https://plum.cachix.org" ];
    nix.settings.extra-trusted-public-keys = [ "plum.cachix.org-1:7e1eApCBvptKCvZYuOb2WDrq57neAoZ/k6353MpPF/s=" ];

You then trust this cache for everything Nix installs on the computer, not only for this project. That
is why `flake.nix` does not do it for you; Nix also ignores such a setting in a project unless you are
one of its trusted users.

## Trying things while it runs

With the program from the dev shell running:

- change something in `templates/counter.plum` (a `.gap`, a `.size`, the button's text) and
  save: the window follows, no rebuild. An error is printed with its line, and the program
  keeps what it had;
- save a file in `assets/` that the window shows (the font, an image you added): it follows
  too;
- press **F12** for the Inspector: click anything in the window to select it, edit its
  values, and find the counter in the *Templates* tab, where **Save** writes the file.

The `Counter` template names its behavior (`Behaviors{.names = {"counter"}}`), and
`addCounter` in `main.cpp` gets the parts it asks for (`label`, `button`). When a part is
missing, the program says so. The guide's sections "Templates", "Behaviors" and "Template
files" have the rest. The nix package is built without dev tools: the files are compiled in
and nothing looks at the disk.

## Renaming the project

Replace `my_app` / `my-app` / `My app` in `CMakeLists.txt` (project, target,
title, description, maintainer), `flake.nix` (`pname`, `my_app` in the program paths, the assets path) and
`main.cpp` (the window title, `my_app_templates`, which is named after the target).

## Updating PLUM

PLUM is the flake input `plum`, a [release](https://github.com/OneBit74/plum/releases) named in
`flake.nix`. For a newer one, read what changed in its notes, put its version there
(`github:OneBit74/plum/v0.2.0`) and refresh the dev shell. Without a version
(`github:OneBit74/plum`) you get the newest commit, which may change the API and may not be in the
binary cache yet; `nix flake update plum` then fetches a newer one.

To work on PLUM and your project together, point the input at your checkout:

    nix develop --override-input plum path:../plum

(use `git+file:../plum` for a checkout with a `build/` directory, which `path:` would copy.)

## Without nix

PLUM's SDK is an archive with PLUM (with dev tools) and all its libraries, compiled. Download the
`plum-sdk` for your system from [PLUM's releases](https://github.com/OneBit74/plum/releases) and
unpack it; below it is in `~/plum`, or `C:\plum` on Windows. You also need
[CMake](https://cmake.org/download/) 3.28 or newer, [Ninja](https://ninja-build.org), and exactly the
compiler named here, as the libraries were compiled with it. Copy this directory as your project, and
run the commands in it.

**macOS** (Apple Silicon, macOS 14 or newer): Xcode 26.4 or newer, or its command line tools
(`xcode-select --install`).

    cmake --preset debug -DCMAKE_PREFIX_PATH="$HOME/plum"
    cmake --build --preset debug
    ./build/debug/my_app

**Linux** (x86_64 or ARM): clang 22 with libc++. On Debian 13:

    sudo apt install clang-22 libc++-22-dev libc++abi-22-dev cmake ninja-build libx11-dev libgl-dev
    cmake --preset debug -DCMAKE_CXX_COMPILER=clang++-22 -DCMAKE_PREFIX_PATH="$HOME/plum"
    cmake --build --preset debug
    ./build/debug/my_app

**Windows** (x86_64): [llvm-mingw 20260616](https://github.com/mstorsjo/llvm-mingw/releases/tag/20260616),
the archive `llvm-mingw-20260616-ucrt-x86_64.zip`; below it is unpacked to `C:\llvm-mingw`. Visual
Studio's compiler does not fit. In PowerShell:

    cmake --preset debug "-DCMAKE_TOOLCHAIN_FILE=C:/plum/lib/cmake/Plum/toolchains/windows-x86_64.cmake" "-DPLUM_LLVM_MINGW=C:/llvm-mingw"
    cmake --build --preset debug
    .\build\debug\my_app.exe

On a PC with an ARM processor (Windows on ARM; SDKs newer than 0.2.0) take the SDK `windows-arm64`,
`llvm-mingw-20260616-ucrt-aarch64.zip` and the toolchain file `windows-arm64.cmake` instead.

`assets/` is copied next to `my_app.exe`, which opens no console window and carries the icon.

CMake remembers the options, so later only the last two commands are needed. The SDK has no
`shaderc`, which compiles shaders of your own (`plum_add_shaders`).

## Giving it away

For Linux without nix, build with PLUM's portable Linux package (`plum-sdk-...tar.gz`) and
its toolchain; `cpack` in the build directory then makes a `.deb` and a `.tar.gz` for Debian
12 and newer. With PLUM's Windows package it makes a `.zip`, and with the macOS SDK (newer than
0.2.0) a `.dmg` with the program as an application. PLUM does not sign that by itself: call
`plum_sign_mac_app(my_app)` above `plum_package` before you give it to others. The commands are in PLUM's user
guide, "Packages of your own program". Set `MAINTAINER` in `CMakeLists.txt` first.

## Things to know

- **The scene is flecs entities**, built with `plum::spawn(parent, components...)`, widgets
  from `plum/ecs/widgets.hpp` (`makeButton`, `makeLabel`, ...). Fruit (dependency injection)
  provides only services, not entities. The PLUM user guide (`docs/GUIDE.md` in the engine)
  has recipes for everything: layout, text fields, scrolling, animation, state, dialogs.
- **Observers run as `const`**: a lambda passed to `observe<...>` cannot be `mutable`; keep
  changing state in a `State`, as the counter does, or a flecs component.
- **Dev mode** exists only against a PLUM with dev tools (`packages.dev`, used by the dev shell,
  and the SDKs; elsewhere build PLUM with `-DPLUM_DEV_TOOLS=ON`). Without it the `plum::dev`
  calls compile to nothing. `main.cpp` makes them in debug builds only, so a release build has none.
- **Assets**: `plum_add_assets` compiles in `PLUM_APP_ASSETS_DIR`. In the build tree it points at `assets/`;
  the nix package points it at the installed copy (`share/my_app/assets`).
- **The web (Emscripten) build** is not set up here; it needs PLUM's web package and your own
  `--preload-file` and shell page (see the guide, "Using PLUM from another project").

## License

The files of this template are under MIT-0: use them as you like, no credit needed, and choose
your own licence for your project. The font keeps its own (`assets/fonts/LICENSE.txt`). A
program you give away also has to say where PLUM's source is (PLUM is under the MPL-2.0) and
carry the notices of the libraries in it: `cmake --install` and `cpack` put them into
`share/doc/<name>/plum` (see "Licences: giving a program away" in PLUM's user guide).
