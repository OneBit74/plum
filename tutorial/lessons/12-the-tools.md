# The tools behind PLUM

PLUM stands on other people's work. **After this lesson** you know what each tool does for your
program, and where to read more about it. You will meet some of their names in error messages and in
your own code.

## In your code

You use these three directly.

[flecs](https://www.flecs.dev/flecs/) is the entity component system: `world`, `entity`, `set`,
`observe`. The whole UI lives in it, so you can use everything flecs offers on your UI, and keep your
program's own data in the same world. If you read about only one of these tools, read about this one.

[Fruit](https://github.com/google/fruit/wiki) creates the services in `getServices()`: the window,
the renderer, the fonts. Each service says what it needs, and Fruit creates them in the right order.
This is called **dependency injection**. It also lets a test replace the real window by a pretend
one, and PLUM's own tests do that.

[glm](https://github.com/g-truc/glm) has the small vectors, such as `glm::vec2` for a position and
`glm::vec4` for a color.

## Drawing and windows

[bgfx](https://bkaradzic.github.io/bgfx/) talks to the graphics card. Every system has its own way
to do that: Metal on a Mac, Vulkan, Direct3D or OpenGL elsewhere, WebGL in a browser. bgfx has one
interface for all of them, so PLUM draws with the same code everywhere.

[GLFW](https://www.glfw.org/documentation.html) opens windows and delivers the mouse and the
keyboard, on Linux, macOS and Windows, and in a browser.

## Text

Text is harder than it looks, and four tools share the work:

- [HarfBuzz](https://harfbuzz.github.io/) chooses the shapes for a text and puts them in their
  places. In Arabic, a letter looks different at the start and in the middle of a word.
- [FreeType](https://freetype.org/freetype2/docs/) reads the outlines of those shapes from the
  font file.
- [libunibreak](https://github.com/adah1972/libunibreak) knows where a line may end. In Japanese
  there are no spaces to look for.
- [Slug](https://sluglibrary.com/) is a method to draw text on the graphics card directly from its
  outlines. Many programs draw letters into a picture first, and that gets blurry when you enlarge it.
  With Slug, text stays sharp at any size.

## For everybody

[AccessKit](https://accesskit.dev/) tells screen readers what is in the window, so that people who
cannot see it can use your program. PLUM describes its own controls for you.

## Building and checking

**C++26** is the newest version of the language. `plum::spawn` and the bundles of components use
features that older versions do not have. The price is that you need a very recent compiler.

[CMake](https://cmake.org/cmake/help/latest/) describes how the program is built from its files.
`CMakeLists.txt` is its input.

[Nix](https://nixos.org/learn/) fetches the compiler and all the libraries above, in versions that
fit together. Every computer then builds with exactly the same ones.

[Emscripten](https://emscripten.org/docs/) compiles C++ for the browser. If you are reading this in
one, it did so with this tutorial.

[GoogleTest](https://google.github.io/googletest/) runs PLUM's tests, and
[Tracy](https://github.com/wolfpld/tracy) shows where the time goes when a program is too slow.

## The end, and what now

You started with an empty window and built an app. Here is what to do next:

- Build something small of your own. It is the best way to find out what you have not understood yet.
- Keep the [guide](../../docs/GUIDE.md) at hand. It has every component, and recipes to copy.
- Look at the [examples](../../examples): a calculator, a clock and a paint program, each in one file.
