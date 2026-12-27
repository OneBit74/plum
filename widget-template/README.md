# My widgets

A starting point for a library of widgets for programs made with [PLUM](https://github.com/OneBit74/plum).
It has one widget, a row of stars to rate something with; replace it with your own.

| File | What it is |
|---|---|
| `include/my_widgets/rating.hpp` | What programs see: the component `Rating`, `makeRating`, `install` |
| `src/rating.cpp` | What a rating does: clicks, keys, screen readers |
| `templates/` | Template files (`*.plum`), compiled in: how a rating looks |
| `assets/` | The library's images, called `my-widgets/star.png` in every program |
| `gallery/` | A window with the widgets, to try them in while working |
| `tests/` | Drives the widget without a window or a GPU |
| `CMakeLists.txt` | The library (`plum_widget_library`), the gallery and the test |
| `flake.nix` | Dev shell; `nix flake check` builds everything and runs the test |

## Getting started

From an empty directory:

    nix flake init -t github:OneBit74/plum/release#widgets
    git init && git add .                  # flakes only see files git knows
    mkdir -p .nix-profiles
    nix develop --profile .nix-profiles/dev   # a shell with the compiler and every dependency
    cmake --preset debug
    cmake --build --preset debug
    ctest --test-dir build/debug
    ./build/debug/gallery

Without nix, use PLUM's SDK: the [application template's README](https://github.com/OneBit74/plum/blob/main/template/README.md#without-nix)
says how. While the gallery runs, save a file in `templates/` or `assets/` and it follows; F12 opens the
Inspector.

## Making it yours

Replace `my_widgets`, `my-widgets`, `My::widgets` and `MyWidgets` in all files, and rename
`include/my_widgets/`. Then:

- **Keep the prefix.** All libraries of a program share the names of templates, behaviors, materials and
  assets. `my-widgets/Rating` is safe, `Rating` is not. Do not use dots in template names: they stand for paths.
- **One `install(world)`** makes everything known: components, behaviors, templates, materials. It has to
  work when it is called twice, as two parts of a program may both need it.
- **Take colors from the theme** (`Themed`, `surface()`), and look at your widgets in more than one.
- **Think of keys and screen readers.** `Focusable`, `Adjustable` and `Accessible` do most of it; `src/rating.cpp`
  shows how.
- **Add a `LICENSE` file.** Programs that use your library and call `plum_package` then ship it, as most
  licences ask for.

The guide's section [Widgets in a library](https://github.com/OneBit74/plum/blob/main/docs/GUIDE.md#widgets-in-a-library)
has the details. PLUM's own [list of libraries](https://github.com/OneBit74/plum/blob/main/docs/WIDGETS.md) takes yours too.

## Using it in a program

Programs compile the library themselves, so it always has their compiler and their PLUM. In a program's
`CMakeLists.txt`, after `find_package(Plum)`:

```cmake
include(FetchContent)
FetchContent_Declare(my_widgets
  GIT_REPOSITORY https://github.com/you/my-widgets
  GIT_TAG v0.1.0)
FetchContent_MakeAvailable(my_widgets)

target_link_libraries(my_app PRIVATE My::widgets)
```

In its code, after the `UiSystem` is made (the image cache is needed for the library's images):

```cpp
#include "my_widgets/rating.hpp"

plum::registerImageAssets(world, *injector.get<plum::IImageCache*>());
my_widgets::install(world);
my_widgets::makeRating(panel, {.value = 3});
```

A nix build has no network. There the program's `flake.nix` gets the library as an input,

    my-widgets = { url = "github:you/my-widgets"; flake = false; };

and hands it to CMake: `cmakeFlags = [ "-DFETCHCONTENT_SOURCE_DIR_MY_WIDGETS=${my-widgets}" ];`
