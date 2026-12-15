# Engine user guide

How to build an application with the engine: the services, the frame loop, the ECS
components (flecs) and what each of them does. For the project's history, decisions and
roadmap see `HANDOFF.md`; for build details see `README.md`.

The code examples in the "Recipes" section are compiled and run by
`tests/docs_examples_test.cpp`, so they match the current API.

## Contents

1. [Conventions](#conventions)
2. [Building and running](#building-and-running)
3. [Modules and services](#modules-and-services)
4. [Setting up an application](#setting-up-an-application)
5. [The frame loop](#the-frame-loop)
6. [Component reference](#component-reference)
7. [Events](#events)
8. [Recipes](#recipes)
9. [Drawing without the ECS](#drawing-without-the-ecs)
10. [Assets: images and fonts](#assets-images-and-fonts)
11. [Pitfalls](#pitfalls)

## Conventions

- **Logical pixels, origin top-left, y down.** All positions, sizes, text sizes, clips and
  pointer coordinates are logical pixels, so a UI has the same physical size on every
  screen. On HiDPI screens one logical pixel is `contentScale` physical pixels (e.g. 2);
  the renderer draws at the full physical resolution (Slug text stays sharp), and layout
  rounds to physical pixels. `IWindow::contentScale()` / `IRenderer::contentScale()`
  report the scale; `IWindow::framebufferSize()` is in physical pixels.
- **Rotation** is in radians; positive turns clockwise on screen.
- **Colors** are `glm::vec4` RGBA in [0, 1] with *straight* (not premultiplied) alpha. The
  renderer premultiplies internally; everything blends with premultiplied alpha.
- **Text size** is pixels per em (roughly the font size in pixels).
- **Draw order:** by `layer` (0-255), then `z`, then scene order (parents before children,
  siblings in creation order). Later draws cover earlier ones.
- **Strings** are UTF-8 (`std::string`).

## Building and running

```sh
nix develop                                  # GCC 16 (clang 22 on macOS), CMake, all dependencies
cmake --preset debug && cmake --build --preset debug
ctest --preset debug                         # unit tests (+ GPU tests, label "gpu")
./build/debug/sandbox/sandbox                # the demo application
nix build                                    # package build, runs the non-GPU tests
```

Environment variables:

| Variable | Effect |
|---|---|
| `ENGINE_BGFX_RENDERER=vulkan\|opengl\|gles\|metal` | Picks the bgfx backend (default: bgfx chooses, Vulkan on Linux, Metal on macOS). Also used by the GPU tests. `gles` needs the GLES build below. |
| `ENGINE_CONTENT_SCALE=<factor>` | Overrides the display's content scale, e.g. `2` to see the HiDPI path on an ordinary screen (the UI then appears twice as large). |
| `ENGINE_ASSETS_DIR=<dir>` | Sandbox only: where `fonts/` and `images/` are found. |
| `ENGINE_DEBUG_ATLAS=1` | Sandbox only: shows image atlas page 0 on a checkerboard. |

The GPU tests (`ENGINE_BUILD_GPU_TESTS`, on in the debug preset) render offscreen through
the real shaders and need a GPU and a display (X11 on Linux). They run on Vulkan and OpenGL
on Linux and on Metal on macOS (`ENGINE_GPU_TEST_BACKENDS`).

### Web (WebAssembly + WebGL2)

```sh
tools/serve-web.sh            # builds, then serves http://localhost:8080/sandbox.html
tools/serve-web.sh 9000       # another port
tools/serve-web.sh --no-build # serve the last build
```

The page needs WebGL2. The canvas fills the browser window; logical pixels are CSS pixels and
the framebuffer has `devicePixelRatio` physical pixels per CSS pixel. Assets are packed into `sandbox.data` and appear at `/assets` in the
browser's in-memory filesystem. On the web, `Application::run` hands the loop to the browser
and does not return; Tracy is compiled out. Clipboard: browsers forbid synchronous reads, so
on the web `IClipboard::clipboardText()` is empty and pasting (Ctrl+V, or the browser menu)
arrives as typed text through the page's `paste` event; copying also writes the system
clipboard through the browser's Clipboard API (needs localhost or HTTPS). Uncaught errors are logged to the browser console
with their stack (`sandbox/web/pre.js`).

`tools/web-smoke-test.sh [screenshot.png]` loads the last web build in headless Chromium
(software WebGL2) and fails unless bgfx starts without uncaught errors.
`nix develop .#web --command tools/web-interaction-test.sh [screenshot.png]` drives the
sandbox in real time over Chromium's DevTools protocol (`tools/web-interaction-test.mjs`):
a click, a click shorter than a frame, typing and Enter in a text field, reordering list
rows by drag and drop, and dragging the panel. It finds the controls through the
`sandbox: anchor ...` lines the sandbox logs after its first frame and checks the
`sandbox: ...` lines its event handlers log, so it does not depend on pixel positions.

### Continuous integration

`.github/workflows/ci.yml` runs on pushes to `main`, on pull requests and on demand
(Markdown-only changes are skipped): `nix build` (builds and runs the non-GPU tests), then
the web build, the browser smoke test and the browser interaction test (screenshots are
uploaded as an artifact). GPU
tests need a GPU and are run locally. The repository is private, so runs use the account's
Actions minutes; caches (nix store, Emscripten libraries, ccache) keep runs short.

### OpenGL ES on the desktop (the web shader path)

```sh
nix develop .#gles --command bash -c 'cmake --preset gles && cmake --build --preset gles && ctest --preset gles'
```

Builds the engine against bgfx compiled for OpenGL ES 3.0 only and runs the GPU tests on it:
the same ESSL shaders WebGL2 uses, on a native GPU.

## Modules and services

| Module (CMake target) | What it gives you |
|---|---|
| `engine_core` | Profiling macros (`ENGINE_ZONE_SCOPED`, Tracy), `SlotMap`. |
| `engine_platform_api` / `engine_platform` | `IWindow` (events, pointer, keyboard), `IClipboard`; GLFW implementation. |
| `engine_render_api` / `engine_render` | `IRenderer`: boxes, text, images, fonts; bgfx implementation. |
| `engine_text` | Fonts (`FontFace`, `SlugFont`), shaping (HarfBuzz, `SlugFont::shape`), UTF-8, text layout and editing (`TextEditor`). |
| `engine_image` | `ImageData`, image decoding, atlas packing. |
| `engine_assets` | `IImageCache`, `IFontCache`: shared, reference-counted assets. |
| `engine_ecs` | flecs components and systems: transforms, visuals, layout, input, focus, text fields, scrolling. |
| `engine_app` | `Application`: the main loop. |

Services are composed with Google Fruit in one place, the *composition root* (see
`sandbox/main.cpp`). Per-entity data lives in flecs, never in services.

| Service | Fruit component | Needs |
|---|---|---|
| `IWindow`, `IClipboard` (same object) | `getWindowComponent()` | `WindowConfig` |
| `IRenderer` | `getRendererComponent()` | `IWindow` |
| `IImageCache` | `getImageCacheComponent()` | `IRenderer`, `AssetConfig` |
| `IFontCache` | `getFontCacheComponent()` | `IRenderer`, `AssetConfig` |
| `Application` | (injected constructor) | `IWindow`, `IRenderer` |

`WindowConfig{title, width, height}` and `AssetConfig{root}` are plain structs you provide.

## Setting up an application

```cpp
fruit::Component<engine::Application, engine::IRenderer, engine::IWindow, engine::IClipboard,
                 engine::IImageCache, engine::IFontCache>
getRootComponent() {
  return fruit::createComponent()
      .registerProvider([] { return engine::WindowConfig{.title = "My app", .width = 1280, .height = 720}; })
      .registerProvider([] { return engine::AssetConfig{.root = "assets"}; })
      .install(engine::getWindowComponent)
      .install(engine::getRendererComponent)
      .install(engine::getImageCacheComponent)
      .install(engine::getFontCacheComponent);
}

int main() {
  fruit::Injector<engine::Application, engine::IRenderer, engine::IWindow, engine::IClipboard,
                  engine::IImageCache, engine::IFontCache> injector(getRootComponent);
  engine::IWindow* window = injector.get<engine::IWindow*>();

  flecs::world world;  // declared after the injector, so it is destroyed first
  engine::registerSceneComponents(world);
  engine::registerImageAssets(world, *injector.get<engine::IImageCache*>());
  // Text without its own font uses the default font.
  engine::registerFontAssets(world, *injector.get<engine::IFontCache*>(), "fonts/Inter-Regular.ttf");
  engine::registerInteractionComponents(world);
  engine::registerLayoutComponents(world);
  engine::registerFocusComponents(world);
  engine::registerTextFieldComponents(world, injector.get<engine::IClipboard*>());
  engine::registerScrollComponents(world);

  const flecs::entity root = world.entity("scene").set<engine::Transform2D>({});
  // ... build the scene under root (see Recipes) ...

  engine::PointerInteraction pointer;
  engine::FocusManager focus;
  engine::ScrollInteraction scrolling;
  injector.get<engine::Application*>()->run([&](engine::IRenderer& renderer) {
    // the frame loop below
  });
}
```

Keep every handle (`FontHandle`, `ImageHandle`) and the flecs world inside the injector's
lifetime: they release GPU resources through the renderer.

## The frame loop

`Application::run` polls window events, calls `beginFrame`, your callback, then
`endFrame`. **While the window cannot be seen it pauses:** a minimized desktop window, or
a hidden browser page (another tab, a minimized browser), gets no frames, and the desktop
loop sleeps in `IWindow::waitEvents()` until something happens instead of spinning
(`IWindow::isVisible()`, `Application::skippedFrames()`). Wall-clock time keeps running,
so animations driven by it jump ahead after a pause. Inside the callback, call the systems in this order:

```cpp
const engine::PointerState pointerState = window->pointer();
scrolling.update(root, pointerState, focus.focused(),    // 1. wheel, scrollbars, keys,
                 window->inputEvents(), seconds);        //    auto-scroll, scroll-into-view
engine::updateLayout(layoutRoot, available, renderer);    // 2. for each layout root
engine::updateWidgets(world, renderer);                             //    widgets: knobs, handles...
engine::updateWorldTransforms(root);                      // 3. local -> world matrices
pointer.update(root, pointerState);                       // 4. Hovered/Pressed, Click, drags
focus.update(root, window->inputEvents(), &pointer);      // 5. focus, KeyInput/TextInput
engine::updateTextFields(world, pointer, pointerState, seconds, renderer);  // 6.
// 7. your game/UI logic: react to tags, change components
engine::submitDrawables(root, renderer);                  // 8. draw the scene
// 9. overlays you draw yourself (visibleClip(entity), effectiveDrawOrder(entity))
```

Why this order: scrolling must change offsets *before* layout so they show in the same
frame; widgets place their parts from this frame's layout; picking needs this frame's transforms; focus needs this frame's press; text fields
need focus and keys; drawing comes last. `renderScene(root, renderer)` is steps 3 and 8 in
one call when you need neither input nor layout.

## Component reference

Kinds: **data** (you set fields), **tag** (no data, presence matters), **written by**
(maintained by a system; read it, do not set it).

### Scene and transforms (`ecs/components.hpp`, `ecs/scene.hpp`)

| Component | Kind | Effect |
|---|---|---|
| `Transform2D{position, rotation, scale}` | data | Placement relative to the flecs parent (`child_of`). Scale, then rotate, then translate. Layout overwrites `position` of laid-out items. Also gives the entity flecs' `OrderedChildren`, so children keep creation order. |
| `WorldTransform2D{matrix}` | written by `updateWorldTransforms` | Parent world × local. Entities without `Transform2D` pass the parent's through. |
| `DrawOrder{layer, z}` | data | Draw order (see Conventions). Default: layer 0, z 0. Applies to this entity's own visuals only, not to its children. |
| `Hidden` | tag | The entity and its whole subtree are not drawn, picked, focused or laid out. |
| `StackingContext{order, raiseOnPress, keepInView}` | data | A window (panel, card, dialog): the entity and its whole subtree draw as one unit relative to other contexts on the same layer, all in front of or all behind them, by `order` (higher in front). Inside, `z` orders as usual; descendants use the context entity's layer. Its own area (LayoutRect, else BoxVisual/ImageVisual) blocks the pointer: nothing behind it can be hovered, pressed, dropped on or wheel-scrolled. With `keepInView` (default) an outermost window that grew or was moved past the viewport's edge is shifted back inside by `updateWidgets` (not while dragged). New contexts open in front; pressing inside one brings it to the front (`raiseOnPress`); `bringToFront(entity)` does it in code. `stackingContextOf(entity)`, `effectiveDrawOrder(entity)` (layer, stack, z: for overlays you draw yourself, like focus rings). Nested contexts count as part of the outer one. |

### Visuals

| Component | Effect |
|---|---|
| `BoxVisual{size, color, pivot, cornerRadii}` | A filled rectangle. `pivot` is the point of the box on the entity's origin: (0,0) top-left, (0.5,0.5) center (default). `cornerRadii` rounds the corners: top-left, top-right, bottom-right, bottom-left (`glm::vec4{8}` for all four, `{8, 8, 0, 0}` for the top only); radii too large for the box shrink together, as in CSS, so `glm::vec4{h / 2}` makes a pill and a square with half its side a circle. Picking leaves the cut-off corners out. Edges are antialiased, also when rotated or scaled. |
| `ImageVisual{path, image, size, tint, pivot, uv}` | An image. Give `path` (loaded through the image cache when the component is set) or `image` (an `ImageHandle`). Zero `size` = the image's pixel size. `uv` selects a part of the image. Holds the image alive. |
| `GradientVisual{from, to, vertical, size, cornerRadii}` | A linear gradient (left to right, or top to bottom) filling the `LayoutRect` (or `size` from the origin); drawn after the box, before the border. Corners as the entity's `BoxVisual` unless `cornerRadii` is given. Layer two for two-axis effects (the color picker's field is white→hue under transparent→black). |
| `BorderVisual{size, width, color, cornerRadii}` | An outline `width` thick inside the `LayoutRect` (or `size` from the origin), following the entity's `BoxVisual::cornerRadii` unless `cornerRadii` is given. With a `BoxVisual` of the same rect (and no gradient) both draw as one quad. The focus ring rounds around rounded controls (their radius plus the ring's distance). |
| `InteractiveColors{normal, hovered, pressed, dropTarget, dragging}` | Box colors by state for an `Interactive` entity: the scene draws the first that applies (dragged, drop target, pressed, hovered, else normal) instead of `BoxVisual::color`. `InteractiveColors::fromBase(color)` derives a set. |
| `TextVisual{fontPath, font, text, size, color, features, align, wrap}` | Text. The pen starts on the baseline at the origin (laid out: at the top-left, first baseline below it). Font: `fontPath` (loaded through the font cache when the component is set), else `font` (a `FontHandle`), else the default font from `registerFontAssets`. Holds the font alive. `align` (`TextAlign`: `Start`, `Left`, `Center`, `Right`, `End`; Start/End follow the paragraph direction, so right-to-left text aligns right by default) places each line inside the `LayoutRect`, or around the pen when not laid out. `wrap` (laid out only) breaks lines to the rect width; layout then gives the text the height of its lines (a second measure/arrange pass) and lets it narrow to its widest word. |

One entity may have a box, a border, an image and text at once; they draw in that order.

### Theme (`ecs/theme.hpp`)

| Component | Kind | Effect |
|---|---|---|
| `Theme{colors, textSize, smallTextSize, titleTextSize}` | world singleton | The palette: a color per `ThemeColor` role (`Window`, `Surface`, `Raised`, `Field`, `Border`, `Text`, `TextDim`, `TextOnAccent`, `Accent`, `Selection`, `Focus`, `Scrollbar`, `Danger`). `Theme::dark()` (the default when none is set), `Theme::light()`; `theme[role]`, `theme.set(role, color)`; `themeOf(world)`. |
| `Themed{box, text, border, interactive}` | data | Takes the entity's box, text and border colors from theme roles (resolved when drawing, so `world.set<Theme>(...)` restyles everything at once). `interactive`: hover/press/drop/drag colors derived from the box role, like `InteractiveColors::fromBase`. |

Engine parts use the theme unless given colors: text fields (`Text`, `TextDim`,
`Selection`), scrollbars (`Scrollbar`), the focus ring (`Focus`), and the widgets (dropdown:
`Raised`, `Surface`, `Accent`, `Text`; slider: `Field`, `Accent`; resize handle: `Border`).
Their color fields are `std::optional`: set one to override the theme for that part.

### Layout (`ecs/layout.hpp`)

| Component | Kind | Effect |
|---|---|---|
| `LayoutContainer{direction, padding, gap, align, justify}` | data | Arranges its children that have a `LayoutItem`, in creation order. `direction`: `Row`/`Column`. `padding`: left, top, right, bottom. `align` (across): `Start`, `Center`, `End`, `Stretch` (fills items across, except those with a `fixed` size there). `justify` (along, when nothing grows): `Start`, `Center`, `End`, `SpaceBetween`. |
| `LayoutItem{width, height, minSize, maxSize, shrink}` | data | Takes part in the parent's layout. Each axis: `SizeRule::fit()` (content size), `fixed(px)`, `grow(weight)` (content + share of the leftover; across the direction it fills). `minSize`/`maxSize` per axis (negative min = automatic, see below); `shrink` = weight for giving up space (0: never below the fit size). |
| `LayoutRect{size, contentMin}` | written by `updateLayout` | The entity's rectangle; its top-left corner is the entity's origin. A box or image then fills it (their own size and pivot are ignored), text starts at the first baseline, and the whole rect is the hit area. `contentMin`: the smallest size its content can take (for resize handles). |

Content sizes for `fit`: text = measured text; image = `ImageVisual::size`; container =
children + gaps + padding; text field = placeholder width (multi-line: at most 12 em) and
`rows` lines (never its content). Sizes are then clamped to `minSize`..`maxSize`.

When the items of a container need more room than it has, they **shrink** along its
direction in proportion to `shrink` × size, each down to its minimum (the others give up
more); across the direction, an item wider than the container is narrowed to it, down to
its minimum. Growing stops at `maxSize` and the rest goes to the other growing items.
Automatic minimums: text and images keep their size (labels never squash), text fields go
down to one em plus padding (their text scrolls), containers need their items' minimums
plus gaps and padding (only padding along an axis they scroll), boxes 0. A `fixed` size
does not shrink, and grows to that automatic minimum when its content needs more (like
CSS's `min-width: auto`: a 320 px panel whose button label gets longer widens instead of
letting the button overflow); give it a `minSize` to keep it fixed (the content then
overflows) or to let it shrink; wrapping text (`TextVisual::wrap`)
narrows down to its widest word and grows in height instead. Shrinking propagates: a narrowed
container lays its own items out in the smaller space. Positions are rounded to whole
(physical) pixels. `updateLayout(root, available, renderer)` needs a `LayoutContainer`
on `root`; without a `LayoutItem` the root is exactly `available`.

### Pointer interaction (`ecs/interaction.hpp`)

| Component | Kind | Effect |
|---|---|---|
| `Interactive` | tag | Can be hovered, pressed, clicked. Hit area: `LayoutRect`, else `BoxVisual`, else `ImageVisual` rectangle. |
| `Hovered` | written by `PointerInteraction` | The pointer is over this entity (topmost only). |
| `Pressed` | written by `PointerInteraction` | The primary button went down on it and is still down. |
| `Draggable{target, horizontal, vertical, min, max, threshold, dropKind, returnUnlessDropped}` | data | Pressing this entity and moving the pointer moves `target` (default: the entity itself) by writing its `Transform2D::position`. The point grabbed on the target stays under the pointer, also under rotated or scaled parents and while the parent or the target moves, rotates or scales during the drag. `horizontal`/`vertical` select the axes, `min`/`max` clamp the position (parent space). Movement below `threshold` logical pixels (default 3) is still a click; past it the drag starts and the release does not click. Adds `Interactive`. A laid-out target keeps its slot while dragged and goes back into it afterwards (or into its new slot if you reordered it). `dropKind` (non-empty) makes it droppable on `DropTarget`s that accept that kind; `returnUnlessDropped` puts it back at its start position when no target took it. |
| `BeingDragged` | written by `PointerInteraction` | On the drag's target (what moves) while dragging; layout leaves its position alone. |
| `DropTarget{accepts}` | data | Receives drops of `Draggable`s whose `dropKind` equals `accepts` (empty: any non-empty kind). Hit like `Interactive` entities, but need not be `Interactive`; the dragged subtree is skipped. `pickDropTarget(root, point, kind, skip)` finds one. |
| `DropHovered` | written by `PointerInteraction` | On the `DropTarget` under a droppable drag. |
| `TracksPointer` | tag | While the entity is held, `PointerHeld{position, local, released}` is emitted on it at the press, every frame, and at the release: follow the pointer from the press on (color fields, canvases, custom sliders). |
| `Dragging` | written by `PointerInteraction` | On the `Draggable` entity while a drag is active. `pointer.dragging()` returns it. |

`pick(root, point)` returns the topmost interactive entity at a point, respecting draw
order (layer, stacking context, z, scene order), transforms, `Hidden` and scroll clipping;
a stacking context's area in front of the point blocks it. `pickTopmost` also returns
such blocking areas.

A drag updates the target's `WorldTransform2D` in the same frame (through
`updateWorldTransforms(entity, parentWorld)`, which recomputes one subtree), so dragged
things do not lag a frame behind the pointer.

### Keyboard focus (`ecs/focus.hpp`)

| Component | Kind | Effect |
|---|---|---|
| `Focusable` | tag | Can receive focus: Tab/Shift+Tab cycle in scene order, clicking focuses it. |
| `Focused` | written by `FocusManager` | Has focus. Receives `KeyInput`/`TextInput`. |
| `AcceptsText` | tag | Enter/Space are input for it instead of activating it as a button. |
| `KeepsFocus` | tag | Presses on it or anything inside it leave focus where it is (scrollbars, a dropdown's popup). |

A focused `Interactive` entity without `AcceptsText` is clicked by Enter or Space (a
`Click` event), unless a `KeyInput` observer already handled the key. Clicking anything that is not focusable clears focus.
`FocusManager::focus(entity)` sets focus from code.

**The focus ring is an entity** (tag `FocusRing`, `focus.ring()`): the `FocusManager`
keeps it as a child of the focused entity, a `BorderVisual` just outside its rect (or box
or image), so it moves, clips and stacks with it, and hides it when nothing is focused.
Its look comes from the world singleton `FocusRingStyle{enabled, gap, width, color,
zOffset}` (`world.set<engine::FocusRingStyle>({...})`); `enabled = false` turns it off.

### Text fields (`ecs/text_field.hpp`)

| Component | Effect |
|---|---|
| `TextField{fontPath, font, size, placeholder, multiline, rows, padding, colors…, features, align, maxLength, password}` | An editable field. `maxLength`: at most that many characters (pastes are cut to fit). `accepts`: a `bool(char32_t)` filter for typed and pasted characters (`engine::textFilters::digits`, `decimal`, `hexDigits`, or your own). `password`: one bullet per character, no copy or cut, single-line. Ctrl+Z (Mac: Cmd+Z) undoes (typing a word or a run of Backspaces is one step), Ctrl+Y or Ctrl+Shift+Z (Mac: Cmd+Shift+Z) redoes; `editor.undo()`/`redo()` do the same in code. `align` places each line like `TextVisual::align` (right-to-left text starts at the right edge; lines wider than the field start at the left and scroll). Must be laid out (`LayoutItem`); give it a `BoxVisual` for a background. Font as in `TextVisual`. Fit size: placeholder width (multi-line: at most 12 em, and the placeholder wraps) by `rows` lines. Multi-line fields whose text is taller than the field show a scrollbar in the right padding (drag the thumb, press beside it to page) and scroll with the wheel; they follow the caret after edits and caret moves only, so scrolling away sticks. `textFieldScrollbarThumb` / `textFieldCanScroll` expose the bar. Adds `Interactive`, `Focusable`, `AcceptsText` automatically. Read the text with `get<TextField>().text()`; set it with `ensure<TextField>().editor.setText(...)`. The fields after `caretColor` are internal state. |

Keys follow the world's **shortcut style** (`ShortcutStyle`, in `platform/input.hpp`).
`Standard` (Windows, Linux): arrows (Ctrl: words, Shift: select), Home/End (multi-line:
visual line, Ctrl: whole text), Up/Down (multi-line), Backspace/Delete (Ctrl: words),
Ctrl+A/C/X/V, Escape (clear selection), Enter (single-line: submit; multi-line: new line,
Ctrl+Enter: submit). `Mac`: Cmd replaces Ctrl for A/C/X/V/Z, Cmd+Shift+Z redoes and
Cmd+Enter submits; Option+arrows and Option+Backspace/Delete act on words; Cmd+Left/Right go
to the start/end of the visual line, Cmd+Up/Down to the start/end of the text (Shift
selects), Cmd+Backspace/Delete erase to the line's start/end; Option+letters type (dead
keys), Ctrl+letters bubble on. The style is the world singleton
`KeyboardShortcuts{style}`; unset, `hostShortcutStyle()` applies: `Mac` on macOS and, on
the web, in browsers on a Mac, iPhone or iPad; `Standard` elsewhere. Force one with
`engine::setShortcutStyle(world, engine::ShortcutStyle::Standard)`, read it with
`engine::shortcutStyleOf(world)`. Mouse: click places the caret, drag selects, double
click selects a word. Long text scrolls inside; multi-line text wraps at the field width.

### Scrolling (`ecs/scroll.hpp`)

| Component | Effect |
|---|---|
| `ScrollContainer{vertical, horizontal, wheelStep, showScrollbars, scrollbarColor, smooth}` | On a `LayoutContainer` with a fixed or grow size: children keep their full size and are shifted by `offset`; the subtree is clipped to the container. `offset` (set it to jump), `content` and `viewport` are maintained by layout; `target`/`animating` by smooth scrolling (`destination()` is where it is heading); `barActive` widens a hovered or dragged bar. |
| `ScrollbarTrack{axis}` | Created automatically: two children of every `ScrollContainer` (0 = horizontal bar, 1 = vertical), invisible 12 px `Interactive` strips along the edges, placed by layout and `Hidden` while there is nothing to scroll. They take presses on the bar (the content below is not clicked, focus does not change). Not `LayoutItem`s, so they are not content; skip them if you walk a container's children. |

What scrolls a container (all in `ScrollInteraction::update`):

- **Wheel:** the innermost container under the pointer that can still move, then outer
  ones (chaining). Shift+wheel scrolls sideways. A multi-line text field under the
  pointer that can still scroll takes the wheel first.
- **Scrollbars:** drag the thumb (the content follows at once), or press the track beside
  it to page towards the pointer. Hovered or dragged bars are drawn 8 px wide instead of 4.
- **Keys** (`events`): arrows by `wheelStep`, PageUp/PageDown by 7/8 of the viewport,
  Home/End to the ends, in the innermost container around the focused entity that can
  move, or the one under the pointer when nothing is focused. Not while a text field has
  focus; Ctrl/Alt/Super combinations are left alone, except Cmd+Up/Down, which jump to the
  ends with the `Mac` shortcut style.
- **Auto-scroll:** while something inside is dragged (`Dragging`) or a text field inside
  is drag-selecting, the pointer near or past an edge scrolls, faster the further out.
- **Focus:** when focus moves into a container, the focused entity is scrolled into view.

With `seconds` (a monotonic clock) wheel, keys, paging and scroll-into-view ease towards
their target (`smooth`, about 0.15 s); without it they jump. `visibleClip(entity)` gives
the clip the scene applies to an entity, for overlays you draw yourself.

### Widgets (`ecs/widgets.hpp`)

Sample widgets built from the components above; `registerWidgetComponents(world)` once,
`updateWidgets(world, renderer)` every frame after layout (it sets new widgets up, places
their parts and lays out dropdown popups).

| Component | Effect |
|---|---|
| `Slider{value, min, max, step, knobSize, trackColor, knobColor}` | The entity is the track (give it a `LayoutItem`; it gets a `BoxVisual` if it has none). A `SliderKnob` child is created; drag it or click the track. `ValueChanged{value}` on each change. |
| `ResizeHandle{target, horizontal, vertical, min, max, size}` | A grip at the bottom-right of `target` (default: its parent) that sets the target's `LayoutItem` to fixed sizes, between `max(min, contentMin)` and `max`. Gets a `BoxVisual` if it has none; adds `Draggable`. |
| `ColorPicker{color, alpha, size}` | A saturation/value field, a hue bar, an optional alpha bar, a swatch and a hex field (`#RRGGBB` / `#RRGGBBAA`). Drag in the field and bars, or type a hex value. `ColorChanged{color}` on each change by the user; set `color` to change it from code. Keeps its hue through grey and black. Helpers: `hsvToRgb`, `rgbToHsv`, `colorToHex`, `colorFromHex`. Its parts are created after layout and laid out from the next frame. |
| `Dropdown{options, selected, placeholder, size, maxVisible, colors}` | A selection. The entity is the closed control (give it a `LayoutItem`): it shows the chosen option (or `placeholder`) and an arrow, and gets a background, state colors and focus. Click, or Enter/Space, opens a popup list: a window (`StackingContext`, in front of everything) attached to the scene's top entity, so no panel or scroll list clips it; below the control, or above when there is no room below (`IRenderer::viewportSize()`); scrolling past `maxVisible` options. Choosing emits `SelectionChanged{index}`; Escape, clicking or tabbing elsewhere, or hiding the dropdown closes it. Up/Down: highlight while open, change the selection while closed; typing jumps to the first option starting with the typed letters (within a second of each other). The selected option has a check mark. The popup carries `DropdownPopup{owner}` and its rows `DropdownOption{index}`. |
| `ReorderableChildren{kind}` | On a container: its laid-out children (also later ones) become `Draggable` + `DropTarget` of `kind`; a drop puts the dragged one before or after the target (by half, along the container's direction) and emits `Reordered{moved}` on the container. |

## Events

flecs events are emitted on one entity; subscribe on that entity with
`entity.observe<Event>([](Event& e) { ... })` (or `[] { ... }` for empty events).

| Event | Emitted by | When |
|---|---|---|
| `Click{position, handled}` | `PointerInteraction`, `FocusManager` | Pressed and released on the same `Interactive` entity, or Enter/Space while focused. Bubbles (see below). |
| `DragStart{target, position, pointer}` | `PointerInteraction` | On a `Draggable` entity when the pointer has moved past its threshold. `position`: the target's position before the drag. |
| `DragMove{target, position, pointer}` | `PointerInteraction` | Each frame the target moves; `position` is the new (already written) position. |
| `DragEnd{target, position, dropTarget}` | `PointerInteraction` | Release, or the target was deleted / `Draggable` removed mid-drag. `dropTarget`: the `DropTarget` that got the `Drop`, if any. |
| `DragEnter{dragged, handle}`, `DragLeave{dragged, handle}` | `PointerInteraction` | On a `DropTarget` when a droppable drag moves onto / off it. `dragged` is what moves, `handle` the `Draggable`. |
| `Drop{dragged, handle, position, local}` | `PointerInteraction` | On the `DropTarget` under the pointer at release (before `DragEnd`). `local`: in the target's space (top-left origin if laid out). |
| `FocusGained`, `FocusLost` | `FocusManager` | Focus moves. |
| `KeyInput{event, handled}` | `FocusManager` | A key event (not Tab) for the focused entity, bubbling up; with nothing focused it goes to the root. `event.key`, `.action`, `.modifiers`. |
| `TextInput{codepoint, handled}` | `FocusManager` | A typed character (keyboard layout applied), routed like `KeyInput`. |
| `TextChanged` | text field | After every edit. |
| `TextSubmitted` | text field | Enter (single-line) or Ctrl+Enter (Mac: Cmd+Enter) (multi-line). |

Events reach only observers registered *on that entity* (`entity.observe`); world-level
`world.observer<T>().event<E>()` observers do not see them.

**Bubbling.** `Click`, `KeyInput` and `TextInput` are emitted on their target, then on its
parent, grandparent... until an observer sets `handled = true` (`bubble(entity, event)`
does this for your own events). So a list can observe `Click` once for all its rows, and
observers on the scene root receive every key nobody used: **global shortcuts**. With
nothing focused, keys and text go straight to the root. A focused text field handles
typing and its editing keys; shortcuts it does not know (Ctrl+S; on a Mac Cmd+S or any
Ctrl combination) bubble on. Check application shortcuts with
`engine::primaryModifier(input.event.modifiers, engine::shortcutStyleOf(world))`, which is
Cmd on a Mac and Ctrl elsewhere (`wordModifier` likewise gives Option or Ctrl).
**Escape** that nobody handled clears focus (a text field uses the first Escape to
collapse a selection). `PointerState::modifiers` holds Shift/Ctrl/Alt/Super at the
sample, so clicks can check them; text fields extend the selection on Shift+click.

## Recipes

### A button

```cpp
const flecs::entity button =
    world.entity()
        .child_of(parent)
        .set<engine::Transform2D>({})
        .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Row,
                                       .padding = {14, 6, 14, 6}})
        .set<engine::LayoutItem>({})
        .set<engine::BoxVisual>({.color = {0.36F, 0.42F, 0.95F, 1.0F}, .cornerRadii = glm::vec4{6}})
        .add<engine::Interactive>()
        .add<engine::Focusable>();
world.entity()
    .child_of(button)
    .set<engine::Transform2D>({})
    .set<engine::LayoutItem>({})
    .set<engine::TextVisual>({.text = "OK", .size = 16.0F});
button.observe<engine::Click>([](engine::Click&) { /* clicked, by mouse or keyboard */ });
```

Hover and press feedback with theme colors: `.set<engine::Themed>({.box =
engine::ThemeColor::Raised, .interactive = true})` (and `{.text = engine::ThemeColor::Text}`
on the label); with your own color:
`.set<engine::InteractiveColors>(engine::InteractiveColors::fromBase(color))`.

### Theming

```cpp
// Panels and labels take their colors from the theme...
panel.set<engine::Themed>({.box = engine::ThemeColor::Window, .border = engine::ThemeColor::Border});
title.set<engine::Themed>({.text = engine::ThemeColor::Text});
// ...so switching the theme restyles them (and the widgets) in the next frame.
world.set<engine::Theme>(engine::Theme::light());
engine::Theme brand = engine::Theme::dark();
brand.set(engine::ThemeColor::Accent, {0.9F, 0.4F, 0.1F, 1.0F});
world.set<engine::Theme>(brand);
```

### A laid-out panel

```cpp
const flecs::entity panel =
    world.entity()
        .child_of(root)
        .set<engine::Transform2D>({.position = {40, 40}})  // the panel itself is placed by hand
        .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Column,
                                       .padding = {12, 12, 12, 12}, .gap = 8,
                                       .align = engine::LayoutAlign::Stretch})
        .set<engine::LayoutItem>({engine::SizeRule::fixed(300), engine::SizeRule::fit()})
        .set<engine::BoxVisual>({.color = {0.11F, 0.12F, 0.16F, 1.0F}});
// A row: label on the left, value pushed to the right by a growing spacer.
const flecs::entity row = world.entity().child_of(panel).set<engine::Transform2D>({})
    .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Row})
    .set<engine::LayoutItem>({});
world.entity().child_of(row).set<engine::Transform2D>({}).set<engine::LayoutItem>({})
    .set<engine::TextVisual>({.text = "Volume"});
world.entity().child_of(row).set<engine::Transform2D>({})
    .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fixed(1)});
world.entity().child_of(row).set<engine::Transform2D>({}).set<engine::LayoutItem>({})
    .set<engine::TextVisual>({.text = "80 %"});
// Every frame: engine::updateLayout(panel, glm::vec2{0.0F}, renderer);
```

### Dragging: a movable panel and a slider

```cpp
// Drag the panel by its header. The panel is a layout root (updateLayout(panel, ...)),
// so layout leaves its own position alone.
header.set<engine::Draggable>({.target = panel});

// A slider knob on a 200 px track: horizontal only, clamped to the track. The knob is a
// child of the track without LayoutItem, so layout does not place it.
const flecs::entity knob =
    world.entity()
        .child_of(track)
        .set<engine::Transform2D>({.position = {0, 3}})
        .set<engine::BoxVisual>({.size = {14, 14}})
        .set<engine::Draggable>({.vertical = false, .min = {0, 3}, .max = {200, 3}, .threshold = 0});
float volume = 0.0F;
knob.observe<engine::DragMove>([&volume](engine::DragMove& move) {
  volume = move.position.x / 200.0F;  // 0..1
});
```

### Drag and drop: a reorderable list

The widget does it all (see Widgets): `list.set<engine::ReorderableChildren>({.kind =
"row"})`. By hand, which also shows the pieces:

```cpp
// Every row is both draggable and a drop target for rows. Rows are laid out: while one
// is dragged it keeps its slot; dropped on another row it moves before or after it.
row.set<engine::Draggable>({.dropKind = "row"}).set<engine::DropTarget>({.accepts = "row"});
row.observe<engine::Drop>([row](engine::Drop& drop) {
  if (drop.local.y < row.get<engine::LayoutRect>().size.y * 0.5F) {
    engine::placeBefore(drop.dragged, row);
  } else {
    engine::placeAfter(drop.dragged, row);
  }
});
```

A dragged entity and its children draw above their siblings by themselves. Highlight the
row under a drag with `InteractiveColors` (its `dropTarget` color) or
`has<engine::DropHovered>()`. Inside a scroll container, dragging near its edge scrolls it.

### Widgets: a slider, a resize handle, a reorderable list

```cpp
engine::registerWidgetComponents(world);  // once; then updateWidgets(world, renderer) every frame

// A slider: the entity is the track (give it a size); a knob is created for it.
const flecs::entity volumeSlider = world.entity()
    .child_of(panel)
    .set<engine::Transform2D>({})
    .set<engine::LayoutItem>({engine::SizeRule::fixed(160), engine::SizeRule::fixed(6)})
    .set<engine::Slider>({.value = 50, .min = 0, .max = 100, .step = 1});
volumeSlider.observe<engine::ValueChanged>([](engine::ValueChanged& changed) { /* changed.value */ });

// A grip at the panel's bottom-right corner that resizes it (never below its content).
world.entity().child_of(panel).set<engine::Transform2D>({}).set<engine::ResizeHandle>({});

// A list whose rows reorder by drag and drop.
list.set<engine::ReorderableChildren>({.kind = "row"});
list.observe<engine::Reordered>([](engine::Reordered& r) { /* r.moved changed place */ });

// A color picker (here without alpha).
const flecs::entity picker = world.entity()
    .child_of(panel)
    .set<engine::Transform2D>({})
    .set<engine::LayoutItem>({})
    .set<engine::ColorPicker>({.color = {0.9F, 0.4F, 0.1F, 1.0F}, .alpha = false});
picker.observe<engine::ColorChanged>([](engine::ColorChanged& c) { /* c.color */ });

// A dropdown selection.
const flecs::entity quality = world.entity()
    .child_of(panel)
    .set<engine::Transform2D>({})
    .set<engine::LayoutItem>({engine::SizeRule::fixed(120), engine::SizeRule::fit()})
    .set<engine::Dropdown>({.options = {"Low", "Medium", "High"}, .selected = 1});
quality.observe<engine::SelectionChanged>([](engine::SelectionChanged& s) { /* s.index */ });
```

### A text field

```cpp
const flecs::entity name =
    world.entity()
        .child_of(panel)
        .set<engine::Transform2D>({})
        .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fit()})
        .set<engine::BoxVisual>({.color = {0.07F, 0.08F, 0.1F, 1.0F}})
        .set<engine::TextField>({.size = 15.0F, .placeholder = "your name"});
name.observe<engine::TextSubmitted>([name] {
  const std::string& text = name.get<engine::TextField>().text();
  // ...
});
// Multi-line: .multiline = true, .rows = 4
```

### A scrolling list

```cpp
const flecs::entity list =
    world.entity()
        .child_of(panel)
        .set<engine::Transform2D>({})
        .set<engine::LayoutContainer>({.direction = engine::LayoutDirection::Column,
                                       .gap = 2, .align = engine::LayoutAlign::Stretch})
        .set<engine::LayoutItem>({engine::SizeRule::grow(), engine::SizeRule::fixed(120)})
        .set<engine::ScrollContainer>({});
for (int i = 0; i < 50; ++i) {
  world.entity().child_of(list).set<engine::Transform2D>({}).set<engine::LayoutItem>({})
      .set<engine::TextVisual>({.text = "Row " + std::to_string(i)});
}
```

### Fonts in the scene

```cpp
// Uses the default font from registerFontAssets():
world.entity().child_of(parent).set<engine::Transform2D>({}).set<engine::TextVisual>({.text = "Hi"});
// A specific font by path (loaded once, shared, released with the last entity using it):
world.entity().child_of(parent).set<engine::Transform2D>({})
    .set<engine::TextVisual>({.fontPath = "fonts/Inter-Regular.otf", .text = "Hi", .size = 24});
```

### An image by path

```cpp
world.entity().child_of(parent).set<engine::Transform2D>({.position = {100, 100}})
    .set<engine::ImageVisual>({.path = "images/icon-128.png", .size = {32, 32}});
```

A missing file shows a magenta/black checkerboard and logs an error.

## Drawing without the ECS

`IRenderer` can be used directly between `beginFrame` and `endFrame` (inside the
`Application::run` callback):

```cpp
renderer.drawBox({.center = {200, 100}, .size = {120, 40}, .color = {1, 0, 0, 0.5F}});
renderer.drawText({.font = font.id(), .utf8 = "Hello", .position = {150, 105}, .size = 20});
renderer.drawImage({.image = icon.id(), .center = {300, 100}, .size = {48, 48}});
```

`Box::cornerColors` (top-left, top-right, bottom-right, bottom-left) draws gradients.
`Box::cornerRadii` (same order) rounds corners; `borderWidth` + `borderColor` add a border
inside the edge (fill alpha 0 for an outline only). `roundedBoxDistance` / `fitCornerRadii`
(`render/box.hpp`) give the shape on the CPU, for hit tests.
Each draw takes `layer`, `stack` (sorts between layer and z: everything with a lower stack
draws first; the ECS uses it for stacking contexts), `z`, a `transform` (`glm::mat3`, see `affine2d.hpp`:
`affine2D`, `rotationAround`) and an optional `clip` rectangle. `viewportSize()` is the
drawable area in logical pixels. When a font gains glyphs,
only its new texture rows are uploaded (`stats().fontUploadBytes`). `stats()` reports the last
frame's draw calls, quads and atlas pages.

## Assets: images and fonts

- **Images:** `IImageCache::load(path)` loads PNG/JPEG/TGA/BMP once per path and returns an
  `ImageHandle` (reference-counted; the last copy frees the image). `add(ImageData)`
  uploads generated pixels (`makeImage(w, h, rgba)`). Small images share atlas pages and draw
  in one batch. Failures give the placeholder checkerboard.
- **Fonts:** `IFontCache::load(path)` loads a TTF/OTF once per path and returns a
  `FontHandle`. In the ECS, give `TextVisual`/`TextField` a `fontPath` or a handle, or rely
  on the default font (`registerFontAssets`); for `IRenderer::drawText` pass
  `handle.id()`. Fonts start with printable ASCII; any other glyph is built the first time
  text uses it (characters the font lacks show as a box). A missing font gives an empty
  handle, and its text is not drawn.
- **Shaping:** all text is shaped by HarfBuzz, line by line: kerning, ligatures (Inter
  turns `->` into an arrow), combining marks placed on their base, and complex scripts the
  font covers. Drawing, `measureText`, layout, wrapping and the text field's caret and
  selection all use the same shaped runs, so they agree. `SlugFont::shape(line)` returns a
  `ShapedRun` (glyph ids, clusters, advances, offsets in em; `caretAt(byte)`,
  `offsetAt(x)`), cached per string. Inside a ligature the caret is spread evenly over it.
  OpenType features: `Text::features`, `TextVisual::features` and `TextField::features`
  take HarfBuzz feature strings, comma separated: `"tnum"` (tabular digits: numbers that
  change keep their width), `"-liga"`/`"-calt"` (no ligatures / contextual alternates),
  `"ss01"`, `"cv05=2"`; measuring, layout and editing use them too.
- **Right-to-left text (bidi):** each line is ordered for display by the implicit part of
  the Unicode Bidirectional Algorithm: a line starting with Hebrew or Arabic runs right to
  left, Latin words and numbers inside it keep their order, and right-to-left words inside
  left-to-right text are reversed in place. Carets sit on a character's leading edge
  (right edge in right-to-left runs), clicks pick the nearest caret, and selections across
  direction changes are drawn as several boxes (`ShapedRun::spans`). Arrow keys move
  logically (through the text order), as in most editors. Not supported: explicit
  direction controls (RLE, LRI and friends), a forced paragraph direction, and
  right-aligning right-to-left paragraphs (text starts at the left like all text).
- **Fallback fonts:** `fontHandle.setFallbacks({hebrew, arabic})` gives a font a chain of
  fonts for characters it lacks (the handle keeps them loaded; it applies wherever the
  cached font is used, including the scene's default font). Shaping splits each line into
  runs by the first font that has each character (spaces join a run only between two of
  its characters; combining marks stay with their base), and the renderer draws each run
  from its own font. Characters no font has show the main font's box. Test fonts:
  `assets/fonts/NotoSansHebrew-Regular.ttf`, `NotoSansArabic-Regular.ttf` (OFL, see
  `LICENSE-Noto.txt`; made by `tools/make_test_fonts.sh`).

Paths are relative to `AssetConfig::root`.

## Pitfalls

- **Register before use.** Call the `register*Components` functions before creating
  entities with those components; `registerTextFieldComponents` must come before any
  `TextField` is added.
- **Lifetimes.** Handles release GPU resources through the renderer: keep them (and the
  flecs world) inside the injector's lifetime. Components hold their fonts and images;
  for immediate-mode `drawText`, a bare `FontId` does not keep a font alive, so hold the
  `FontHandle`.
- **Laid-out entities ignore their visual's size and pivot**; set sizes through
  `LayoutItem`. Text fields are sized by placeholder and `rows`, not by their text.
- **What cannot shrink overflows.** Text and images keep their size, and `fixed` sizes
  need a `minSize` to shrink; if the minimums do not fit, the row overflows.
- **Scroll containers need a fixed or grow size**; with `fit` they just grow.
- **Scroll containers have two extra children** (`ScrollbarTrack`); code that walks
  children should skip them.
- **Overlays you draw yourself** (highlights) are not clipped by scroll containers unless
  you pass `visibleClip(entity)` as their `clip`. Better: make them child entities, like
  the focus ring, and they clip and stack with their parent.
- **Children you did not create:** besides scrollbar tracks, `entity.observe<E>()` adds the
  observer as a child entity, the focus ring is a child of the focused entity, sliders
  get a knob child, and dropdowns a label and an arrow (their open popup hangs under the
  scene's top entity). Code that walks children should look for what it needs (e.g.
  `LayoutItem`) rather than count them.
- **Button changes are events, the position is a sample.** `PointerState::buttonEvents`
  lists every primary-button change of the last poll with the pointer position at that
  moment; `PointerInteraction` and `ScrollInteraction` replay them in order, so a click
  shorter than a frame still clicks and presses/releases act where they happened.
  `position` and `primaryDown` are the state at the end of the poll. If you handle buttons
  yourself, iterate `buttonTransitions(pointerState, wasDown)` (it also covers hand-built
  states without events) and pick presses at the event position (or `pressPoint()`).
- **Dragged laid-out items go back into their slot** when the drag ends (layout places
  them again). To move one for good, reorder it (`placeBefore`/`placeAfter`) or take it
  out of the layout.
- **`DrawOrder` is per entity:** raising a parent's z does not raise its children. To keep
  a panel and its children together in front of or behind other panels, make the panel a
  `StackingContext` (z values then only matter inside it).
- **Overlays need the window's order:** draw them with `effectiveDrawOrder(entity)` (its
  `stack` too), or they sort as if outside any window.
- **Component pointers do not survive structural changes:** adding or removing a
  component or tag (also inside observers you trigger) moves the entity to another flecs
  table; re-read components afterwards or copy them first.
- **Web stack size:** the engine links web programs with a 1 MiB stack
  (`-sSTACK_SIZE=1MB` from `engine_core`); Emscripten's 64 KiB default overflowed, which in
  release builds shows up as heap corruption (e.g. a crash in `malloc`), not a clear error.
- **Events are entity-local** (see Events).

## Keeping this guide current

Every change to a public header, component, event, service or the frame loop updates this
guide in the same commit, and the recipes stay compiled by `tests/docs_examples_test.cpp`.
