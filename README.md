# PLUM

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="logo/name-dark.svg">
  <img src="logo/name-light.svg" height="128" alt="PLUM">
</picture>

PLUM (Portable Layout & UI Machine) is a C++ library for user interfaces, in desktop programs and in
games. The same code runs on macOS, Linux and Windows, and in the browser.

<img src="docs/images/showcase.png" width="954" alt="A music library made with PLUM: playlists in a tree, songs in a table, and a panel with a cover, a slider, a dropdown and switches">

- **Just looking?** The [sandbox](https://onebit74.github.io/plum/sandbox/) shows every feature, and the
  [examples](https://onebit74.github.io/plum/examples/) are small programs. Both run in your browser.
- **New to UI programming?** The [tutorial](https://onebit74.github.io/plum/) takes you from an empty window
  to a finished app, with running examples. You need to know C++, nothing else. It is itself made with PLUM;
  you can also [read it here](https://github.com/OneBit74/plum/blob/v0.3.0/tutorial/lessons/01-what-a-ui-is.md).
- **Looking something up?** The [guide](https://github.com/OneBit74/plum/blob/v0.3.0/docs/GUIDE.md) has every component, and recipes to copy.
- **Want to see code?** That of the [examples](https://github.com/OneBit74/plum/tree/v0.3.0/examples) is short and complete.

## What it looks like in code

A text that counts how often a button was clicked:

```cpp
const plum::State<int> count{0};

const flecs::entity label = plum::makeLabel(page, "");
plum::bindText(label, [count] {
  return "Clicked " + std::to_string(count.get()) + " times";
});

const flecs::entity button = plum::makeButton(page, "Click me");
button.observe<plum::Click>([count](plum::Click&) { count.set(count.get() + 1); });
```

The click changes the number and nothing else; the text follows. Everything on the screen is an entity
with components, in the entity component system [flecs](https://www.flecs.dev/flecs/).

## Why PLUM?

Desktop toolkits rarely fit into a game, and game UIs rarely make a good desktop program. PLUM does
both.

- **For the desktop:** tables, trees, docking, menu bars, several native windows, undo, input methods
  and screen reader support.
- **For games:** everything is drawn on the GPU, with custom shaders, gamepad navigation and
  animation. The UI can also run inside your own [bgfx](https://github.com/bkaradzic/bgfx) renderer, or
  on a texture in the world.
- **Sharp text** at any size and angle, because it is drawn from its curves.
- **Fast:** a table of 100,000 rows costs no more than one of 10,000: about 1.6 ms of CPU time per
  frame while it scrolls, on an Apple M4. A program where nothing happens can stop drawing.
- **An Inspector** in development builds: press F12, pick any element and change it while the program runs,
  with undo. Give the change to its template, and every copy follows; save it, and it is in your source file.

<img src="https://raw.githubusercontent.com/OneBit74/plum/media/inspector.webp" width="954" alt="The Inspector in a running program: an album card is picked, made wider and purple, and the steps are undone and redone. The change is applied to the card's template, so all three cards follow, and is saved: two lines of album_card.plum changed.">

How it compares:

- **Qt** is far more mature and has many more widgets. PLUM is smaller, its UI code needs
  no moc step, and its MPL-2.0 licence allows static linking in closed programs. Qt has visual designers for
  UI files, and KDAB's GammaRay edits properties of a running program; PLUM's Inspector is built in, and
  goes from the running program to the file.
- **Dear ImGui** is quicker to drop in for debug tools. PLUM keeps its UI between frames, and adds
  layout, theming, animation and accessibility for the interface your users see. Dear ImGui has debug tools
  and a style editor; as PLUM's elements stay, the Inspector can change each one and save it.
- **Electron** gives you the web's ecosystem, and a copy of Chromium in every program. PLUM
  programs are native C++ without a browser engine, and still run in a browser as WebAssembly.
- **RmlUi** brings HTML and CSS to games. In PLUM the UI is typed C++, or template files that
  reload while you develop, and windows, file dialogs and screen readers are included.

## How far it is

PLUM is young. The version is 0.3, and until 1.0 a new minor version may change the API
([what stays compatible](docs/GUIDE.md#what-stays-compatible)). Embedding, UI in textures, custom shaders
and native Wayland are experimental.

| System | State |
|---|---|
| macOS (Apple Silicon) | Developed here every day; all tests pass, also on the GPU |
| Linux (x86_64, ARM) | All tests pass, with the GPU in software; little used on real desktops so far |
| Windows (x86_64) | Built on other systems; the tests pass in Wine, but nobody has run it on a real PC yet |
| Windows (ARM64) | Built on other systems; nobody has run it yet |
| Browser (WebGL 2) | Works in Chrome, Firefox and Safari, also on a phone |

If you try PLUM on one of the less used systems, a [report](../../issues/new/choose) helps, also when
everything works.

## Start a project

PLUM needs a very recent compiler: GCC 16 or clang 22. [Nix](https://nixos.org/download/) brings it, with all the
libraries, on Linux and macOS. In an empty directory:

```sh
nix flake init -t github:OneBit74/plum/release
git init && git add .
mkdir -p .nix-profiles && nix develop --profile .nix-profiles/dev
cmake --preset debug && cmake --build --preset debug
./build/debug/my_app
```

[Lesson 2](https://github.com/OneBit74/plum/blob/v0.3.0/tutorial/lessons/02-first-window.md) of the tutorial explains each step, and how to download PLUM
compiled from its [binary cache](template/README.md#plums-binary-cache). Without that, Nix compiles it. For ways without Nix, see
the [template's README](template/README.md).

To write widgets that other programs can use, start from [`widget-template/`](widget-template/README.md)
(`nix flake init -t github:OneBit74/plum/release#widgets`). Libraries by others: [docs/WIDGETS.md](docs/WIDGETS.md).

To look around first, run the demo with every feature: `nix run github:OneBit74/plum`. Without
the binary cache this first builds PLUM, which takes a while.

## Contribute

Problems, ideas and pull requests are welcome: see [CONTRIBUTING.md](CONTRIBUTING.md). What is planned is in the
[roadmap](docs/ROADMAP.md). Please report security problems [privately](SECURITY.md).

## License

PLUM is licensed under the [Mozilla Public License 2.0](LICENSE) (MPL-2.0), except where
listed below. You can use it in open and closed programs, linked statically or not. If you
give a program away, tell its users where to get the source of the PLUM files in it, and
publish the changes you made to those files under the MPL. Your own files stay yours.

Code meant to be copied is under [MIT-0](licenses/MIT-0.txt) instead, which asks for nothing,
not even a credit: `template/`, `widget-template/`, `examples/`, `sandbox/`, `tutorial/`, `docs/examples/` and the code shown
in the guide (`docs/GUIDE.md`).

PLUM's logo (`logo/`) is reserved. Show it to refer to PLUM, but do not use it for your own work:
[logo/LICENSE.md](logo/LICENSE.md).

Fonts, the Slug shader code and the libraries PLUM links have their own licences:
[THIRD_PARTY.md](THIRD_PARTY.md).

Copyright (c) 2026 Alexander Jung
