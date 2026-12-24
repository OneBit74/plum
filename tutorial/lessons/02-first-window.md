# Your first window

In this lesson you set up a project and open a window. After that you change what is in it and see
the result a moment later.

## Get the tools

PLUM needs a very recent C++ compiler and several libraries. You do not have to install them one by
one: [Nix](https://nixos.org/download/) fetches the right version of each and keeps them apart from
the rest of your system. It runs on Linux and macOS.

Install Nix first. Then switch on its two features that PLUM uses, by adding this line to
`~/.config/nix/nix.conf`:

```text
experimental-features = nix-command flakes
```

> To work without Nix, or on Windows, see "Without nix" in the
> [template's README](../../template/README.md). The code in all lessons is the same.

## Make a project

PLUM comes with a template: a small, complete project that you copy and change. Make an empty
directory and fetch it:

```sh
mkdir my_app
cd my_app
nix flake init -t github:OneBit74/plum
git init
git add .
```

The last two lines matter: Nix only sees files that Git knows about.

Now enter the project's **dev shell**, a terminal that has the compiler and all libraries. The first
time, this takes a while.

```sh
nix develop --profile .nix-profiles/dev
```

Build the program in this shell and start it:

```sh
cmake --preset debug
cmake --build --preset debug
./build/debug/my_app
```

A window opens, with a text and a button that counts clicks.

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

Build it again with `cmake --build --preset debug` and start it. You see two lines of text.

## What the program does

It has four parts. You will spend almost all your time in the second.

**`getServices()`** lists what the program needs from the outside: a window, a renderer that draws
into it, and fonts. The library behind it, Fruit, creates these objects in the right order. You
change this part when you want another window title or size.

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

- Change the texts and the title of the window.
- Add a third label below the two.
- Give the page more room at its edges: change `.padding` from 24 to 80.
- Make the window larger with the mouse. The page grows with it, because it fills the window.

From now on, the code in the lessons goes into `buildScene`. In the
[next lesson](03-entities-and-components.md) you find out what `page` really is.
