# Your first window

**After this lesson** you have a project of your own that opens a window, and you know which part of
its code does what.

## Get the tools

PLUM needs a very recent C++ compiler and several libraries. You do not have to install them one by
one: [Nix](https://nixos.org/download/) fetches the right version of each and keeps them apart from
the rest of your system. It runs on Linux and macOS.

Install Nix first. Then add these lines to the file `/etc/nix/nix.conf`, which needs administrator
rights (`sudo`):

```text
experimental-features = nix-command flakes
extra-substituters = https://plum.cachix.org
extra-trusted-public-keys = plum.cachix.org-1:7e1eApCBvptKCvZYuOb2WDrq57neAoZ/k6353MpPF/s=
```

The first line switches on two features of Nix that PLUM uses. The other two name PLUM's **binary
cache**, a server with PLUM already compiled. The key lets Nix check that a download really comes from
there. This means that you trust us with programs for your computer, for every project that uses Nix.
If you would rather not, leave the two lines out: Nix then compiles PLUM itself, which takes much
longer but gives you the same result.

Restart the computer now, so that Nix reads the file again.

> With Determinate Nix, use the file `/etc/nix/nix.custom.conf` instead. On NixOS, see "PLUM's binary
> cache" in the [template's README](../../template/README.md).

> To work without Nix, or on Windows, see "Without nix" in the
> [template's README](../../template/README.md). The code in all lessons is the same.

## Make a project

PLUM comes with a template: a small, complete project that you copy and change. Make an empty
directory and fetch it:

```sh
mkdir my_app
cd my_app
nix flake init -t github:OneBit74/plum/release
git init
git add .
```

`release` is a branch of PLUM's repository that always has the latest release. The last two lines
matter: Nix only sees files that Git knows about.

Now enter the project's **dev shell**, a terminal that has the compiler and all libraries. The first
time, this takes a while.

```sh
mkdir -p .nix-profiles
nix develop --profile .nix-profiles/dev
```

Build the program in this shell and start it:

```sh
cmake --preset debug
cmake --build --preset debug
./build/debug/my_app
```

A window opens, with a text and a button that counts clicks. If you do not get this far, look here:

- **Nix says that a file does not exist**, although you can see it: run `git add .` again. New files
  are invisible to Nix until then.
- **`nix develop` compiles PLUM for a long time**: Nix does not use the binary cache. Check the lines
  in `/etc/nix/nix.conf`, and that you restarted. The shell prints a tip when the first of the two lines
  for the cache is missing. It also happens when PLUM changed within the last
  hour or so, as the cache is filled after each change. You can let it finish: it works all the same.
- **`cmake` cannot find PLUM**: you are not in the dev shell. Enter it with `nix develop` as above.
  Every new terminal needs this.
- **`cmake --preset` fails in some other way**: you may be in the wrong directory. It has to be the
  one with `CMakePresets.json` in it.

## Start small

The template already uses things that come later in this series. Replace everything in `main.cpp`
with this shorter program:

<!-- code: first-window -->
```cpp
#include <flecs.h>
#include <fruit/fruit.h>

#include "plum/plum.hpp"

using Services = fruit::Component<plum::Application, plum::IWindow, plum::IRenderer,
                                  plum::IClipboard, plum::IFontCache>;

// What the program needs from the outside: a window, something that draws, fonts.
Services getServices() {
  return fruit::createComponent()
      .registerProvider([] {
        return plum::WindowConfig{.title = "My app", .width = 480, .height = 320};
      })
      .registerProvider([] {
        return plum::AssetConfig{.root = plum::programDirectory() / PLUM_APP_ASSETS_DIR};
      })
      .install(plum::getWindowComponent)
      .install(plum::getRendererComponent)
      .install(plum::getFontCacheComponent);
}

// What is in the window.
void buildScene(flecs::entity page) {
  plum::makeLabel(page, "Hello, window", 28.0F);
  plum::makeLabel(page, "Everything you see here is made in buildScene().");
}

int main() {
  fruit::Injector<plum::Application, plum::IWindow, plum::IRenderer,
                  plum::IClipboard, plum::IFontCache> services(getServices);
  plum::IWindow* window = services.get<plum::IWindow*>();
  plum::Application* app = services.get<plum::Application*>();

  // The world holds the UI, and the UiSystem brings it to life.
  flecs::world world;
  plum::UiSystem ui(world, services.get<plum::IClipboard*>());
  plum::IFontCache* fonts = services.get<plum::IFontCache*>();
  plum::registerFontAssets(world, *fonts, "fonts/Inter-Regular.ttf");

  // The root, and on it a page that fills the window.
  const flecs::entity root = world.entity().set<plum::Transform2D>({});
  const flecs::entity page =
      plum::spawn(root, plum::LayoutContainer{.padding = glm::vec4{24}, .gap = 12},
                  plum::surface(plum::ThemeColor::Window));
  buildScene(page);

  // The frame loop: runs until the window is closed.
  app->setOnDemand(true);
  app->run([&](plum::IRenderer& renderer) {
    ui.update(root, plum::uiInput(*window, app->seconds()), renderer);
    ui.draw(root, renderer);
    app->requestFrameIn(plum::UiSystem::nextFrameIn(world));
  });
}
```
<!-- /code -->

Build it again with `cmake --build --preset debug` and start it. You see two lines of text, the first
one large.

> `.title = "My app"` names the member it sets. These **designated initializers** came with C++20.
> The members you leave out keep their defaults, and PLUM uses them everywhere.

## What the program does

It has four parts. You will spend almost all your time in the second.

**`getServices()`** lists what the program needs from the outside: a window, a renderer that draws
into it, and fonts. Some of these need others: the renderer needs the window. The library behind
this, Fruit, works out the order and creates them for you. You change this part when you want
another window title or size.

**`buildScene()`** says what is in the window. It gets `page`, an empty area as large as the window,
and puts two texts into it. `makeLabel` takes the place it goes to, the text and, if you like, a
size.

**The first half of `main()`** prepares the UI. The `world` holds everything that is on the screen,
and the `UiSystem` does the work on it: it reacts to the mouse and keyboard, finds a place for
everything, and draws.

**The loop at the end** is the frame loop from the last lesson. `app->run` calls your function once
for each frame, and the function has the two steps you know: `update` reacts to what happened, `draw`
draws the window. `setOnDemand(true)` lets the program sleep while nothing changes, and
`requestFrameIn` wakes it for things that move by themselves, such as a blinking cursor.

## Try it

- Change the title of the window.
- Change the first text to "My tasks", and add a third label below the two.
- Give the page more room at its edges.
- Make the window larger with the mouse. Why does the page grow with it?

From now on, the code in the lessons goes into `buildScene`. In the
[next lesson](03-entities-and-components.md) you find out what `page` really is.

## Answers

<details>
<summary>The title of the window</summary>

It is `.title` in `getServices()`.

</details>

<details>
<summary>Three labels</summary>

This is the new body of `buildScene`:

<!-- guide-example: three-labels -->
```cpp
plum::makeLabel(page, "My tasks", 28.0F);
plum::makeLabel(page, "Everything you see here is made in buildScene().");
plum::makeLabel(page, "This is the third label.");
```

<img src="images/three-labels.png" width="443" alt="Three lines of text, the first one large">
<!-- /guide-example -->

</details>

<details>
<summary>More room at the edges</summary>

It is `.padding` in `main()`: try 80 instead of 24.

</details>

<details>
<summary>Why the page grows</summary>

It stands directly in the root and says nothing about its size. Such a page is always as large as
the window.

</details>
