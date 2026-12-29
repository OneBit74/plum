# Changelog

What changed for programs that use PLUM. Until 1.0, a new minor version (0.4) may change the API, and a new
patch version (0.3.1) does not.

## Unreleased

- **Linking `Plum::widgets` or `Plum::templates`** is enough for `UiSystem` to know them, whatever a program includes,
  also through a library that links them privately. The definitions `PLUM_WITH_WIDGETS` and `PLUM_WITH_TEMPLATES`,
  which nothing documented, are gone.
- **Textures of your own** (experimental): `IRenderer::addExternalImage` shows a texture or frame buffer that your
  program made with bgfx as an image, for video, cameras and 3D views; `imageChanged` tells that it has new pixels, and
  `reserveViews` gives the program bgfx views that are drawn before the UI. A class of your own that
  implements `IRenderer` needs all three.
- **Images load in the background** (a frame that shows a PNG of 12 megapixels for the first time: 10 ms instead of 273).
  `IImageCache::load` returns at once with the right `size()`; a thread reads and
  decodes the file, and the image shows a moment later. New: `ImageHandle::isLoading`, `IImageCache::isLoading`,
  `finishLoading` and `uploadLoaded`. *It may behave otherwise:* an image is drawn as nothing in its first frame or
  two; `isMissing()` of a file with damaged pixels is true only when loading has ended; `ImageHandle::id()` is
  `kNoImage` until then. A program that uses the cache without `UiSystem` has to call `uploadLoaded()` once per frame.
  `AssetConfig{.imagesInBackground = false}` brings the old way back, and suits tests that build their own cache
  (`UiTest` has it already).
- *Faster:* `imageFileSize` reads the header only, for every format.
- **Threads:** the guide says what may be called from other threads ("Threads"), and the headers what may not. New in the
  promise: `decodeImage`, `makeImage` and the rest of `render/image_data.hpp` work on any thread.
- *Faster:* frames in which thousands of things change while thousands of opaque boxes stay (a probe with 10000 of each:
  11 ms instead of 545 to find what to redraw).
- *Fixed:* the id of an empty `ImageHandle` was that of the first image uploaded, which `IRenderer::drawImage` then drew.
  It is the new `kNoImage`.
- *Fixed:* JSON with half a surrogate pair (`"\ud800"`) in a component's text gave text that was not UTF-8; it is U+FFFD
  now.
- *Fixed:* a font, image or word list that could be read only in part counted as a shorter file; it counts as one that
  cannot be read now, and the message says why.
- *Fixed:* when a function posted with `UiPoster` threw, those posted after it were lost. They run in the next update
  now; the exception leaves `UiSystem::update` as before.
- *Fixed:* after an exception had left `Application::run`, resizing a window could call the frame callback that was gone.
- *Fixed:* on Wayland with OpenGL, every window but the first was drawn cut off after its size changed.

## 0.3.0 (2026-12-28)

**What you may have to change** in a program written for 0.2:

- *The version asked for:* `find_package(Plum 0.3 REQUIRED)` in `CMakeLists.txt` (0.2 does not accept 0.3), `PLUM 0.3`
  in a library's `plum_widget_library`, and `github:OneBit74/plum/v0.3.0` in `flake.nix`.
- *It may not compile:* a class of your own that implements `IFontCache` needs `loadWords` and `unloadWords`; a
  `switch` over `TemplateChange::Kind` needs `EntityMoved`.
- *It may look or behave otherwise:*
  - `SizeRule::fit()` for a table column fits the content; it counted as `minWidth`.
  - A `PathVisual` in a row or column takes the room of its path; it took none. Add `Floating` to one that is only
    drawn over the others.
  - `Interactive` paths and texts without a box, image or layout take the pointer where they are drawn.
  - A template's part that your code moved within an instance stays there when the template moves it.
  - A tree with `Persist` keeps which items are expanded.
- *Remove* your own `SUFFIX`, WebGL and `--shell-file` settings for the web; `plum_program` sets them.

**What is new:**

- **Parts moved in a variant or an instance are kept:** template files have `move("part", "parent")` and
  `moveBefore("part", "sibling")` for parts of a base that a variant (or `use`) has elsewhere, and the Inspector no
  longer refuses to move them. Their place wins over the template's, in instances in the scene too: until now a
  move in the template took such a part along. `restorePlace` puts one back. `TemplateChange::Kind` has a
  new value, `EntityMoved`, which a `switch` over it has to handle.
- A variant that gives a part of its base another name can be saved.
- **Rows of different heights** in lists and tables: with `ListView::fitRows` and `TableView::fitRows` each row is as
  high as its content (texts in a table wrap in their columns), or the program gives each row its height with
  `rowHeights(function)` after the key of `bindList` and `bindTable`.
- **Table columns as wide as their content:** `SizeRule::fit()` is the widest cell seen so far; it counted as
  `minWidth` before. `TableView::columnWidth` is a function that gives columns their widths.
- A scrollbar's thumb that is held still leaves the content where it is when that gets longer or shorter.
- **Paths take the pointer:** an `Interactive` entity with a `PathVisual`, and no box, image or layout, is hit where
  its fill and stroke are drawn; thin strokes are at least 6 pixels wide to grab. `hitsPath`
  (`plum/render/stroke.hpp`) is the test itself.
- **Texts take the pointer** without a layout too: an `Interactive` entity with a `TextVisual`, and no box or
  image, is hit within its lines.
- **`textAreas(entity, begin, end)`** (`plum/ecs/scene.hpp`): the rectangles a part of a text covers.
- **Paragraph direction:** `direction` of `TextVisual`, `TextField` and `Text` (`TextDirection`) sets it where the
  first letter does not tell, for numbers and names in a right-to-left UI.
- **Direction controls** in right-to-left text (LRI, RLI, FSI, PDI, LRE, RLE, LRO, RLO, PDF) work, and brackets
  and numbers with signs stand where Unicode's algorithm (UAX #9) puts them. They are invisible; the
  arrow keys and Backspace pass them by.
- **Thai, Lao, Khmer and Burmese** break lines between words, and fields move and select by them, in programs that
  link a word list (`Plum::words_thai`, `words_lao`, `words_khmer`, `words_burmese`) and load it
  (`IFontCache::loadWords`). A class of your own that implements `IFontCache` needs `loadWords` and `unloadWords`.
- The lines a paragraph wraps to all have its direction and order: a line of Latin words in a Hebrew
  paragraph stood at the left before.
- **Paths take room in a layout:** a `PathVisual` in a row or column was 0 pixels large and now has the size of its
  path. Add `Floating` to one that is only drawn over the others, or give it a fixed `LayoutItem`.
- **`LayoutTransition`** (`plum/ecs/animation.hpp`): on a container, its children ease to their new places and
  sizes when layout changes them, instead of jumping: after adding, removing, sorting and dropping rows, or when a
  panel opens. `seenSize()` (`plum/ecs/scene.hpp`) is how large an entity is seen meanwhile.
- **`Keyframes`** (`plum/ecs/animation.hpp`): an animation through several values, for shakes and pulses.
- **Repeating images:** the edges and middle of nine slices can repeat instead of stretching, and so can a whole
  image (`ImageVisual::repeatX` and `repeatY`; `Image` has them too).
- **Rounded images:** `ImageVisual::cornerRadii`, for avatars and pictures in cards.
- A surface that changes its scale but not its size in pixels is drawn anew at once; what had not moved in
  logical pixels stayed as it was before.
- **Buttons** center their label when they are wider than it; `ButtonStyle::justify` puts it elsewhere.
- **`recordChange(stack, label, state, change)`** (`plum/core/undo.hpp`): what a function did to a `State` as
  one undoable step.
- **`rowLayout(gap)`** (`plum/ecs/spawn.hpp`): the container of things beside each other on one line.
- **`toLocal(entity, point)`** (`plum/ecs/scene.hpp`): a point of the window in an entity's own coordinates.
- **Windows inside the page** (a `NativeWindow` in the browser) are resized by a grip in their corner, unless
  `resizable` is off; `size` follows, and `Persist` keeps it.
- **Phones** (the web): a tap on a text field opens the keyboard, for passwords too; what is typed stays in view.
  An `IWindow` of your own can do the same by `setPasswordInput` and `setTextInputPicker`.
- **Two fingers** zoom and pan what takes the wheel (`TakesWheel`, `WheelTurned`), as a touchpad's pinch does. A
  program with windows of its own passes the second finger on by `HostInput::setSecondFinger`.
- **A long press** of a finger opens the context menu; without one it drags, as before.
- **The web:** `plum_program` makes a program a page, with PLUM's own HTML or yours (`WEB_PAGE`). Remove your
  own `SUFFIX`, WebGL and `--shell-file` settings.
- **`FocusMovesToNextRow`** (`plum/ecs/focus.hpp`): a tag for the container of `bindEach`, a list or a table:
  the focus of a removed row goes to the next one.
- **Tables:** with `TableView::reorderable` the user moves columns, by dragging a header or with Alt+Left and
  Alt+Right (`TableColumnMoved`); `order` has the result, and `Persist` keeps it.
  `frozenColumns` keeps the first ones in view while the others scroll sideways.
- **A cell cursor in tables** (`TableView::cellCursor`): the keyboard and screen readers go from cell to cell,
  and Enter goes to the control in a cell (`TableCursorMoved`, `tableCursor`, `goToTableCell`).
- `requestFocus` works with an entity an event handler was given: it lacked the tag `Focused` before. A click into
  a text field in a row that can be selected leaves the focus there. A container that is not `smooth` no longer
  scrolls twice as far as needed to what gets the focus.
- **Editing in a table's cells:** `editable(get, set)` for a column of `bindTable`, with F2, Enter, a double click
  or typing, Tab to the next cell, and a reason under a text that is refused (`TableCellEdited`, `editTableCell`).
- **Menu bars** narrower than their titles collect the menus that do not fit in a last one, "»".
- **Menus:** keys and text that arrive in the frame a menu opens in are the menu's; they went to what had
  the focus before. Popups that would leave the window at the right are moved left.
- **Lists:** `bindList` takes a function for an item's text; typing then jumps to the item.
- **`Persist`** keeps the expanded items of a `TreeView`, and with `selection` what is chosen in a tree, a list
  or a table. A tree that already has `Persist` opens as the user left it from now on.
- **Switches:** the track's color fades while the knob slides.
- **Split panes** cut off what does not fit into a pane; it lay over the next one before.
- **Tooltips** of something larger than the scroll container around it appear below the part that shows; they
  were at the end of the content before.
- **Docking:** a window torn off a `DockSpace` takes other tabs beside its own, and where windows overlap, the
  one in front gets the dropped tab.
- **Programs for macOS:** with the macOS SDK, `plum_package` makes an application in a `.dmg`, and the program has
  its assets beside it. `plum_sign_mac_app` signs it if you want that; PLUM signs nothing by itself.
- **The SDK** has all licences in one place, `share/doc/plum`.
- **The Inspector:**
  - goes back to what was selected before, and forward again: arrow buttons, Ctrl+[ and Ctrl+] (Cmd on a Mac);
  - pins details and render views to an entity, to compare several or change one and watch another
    (`plum::dev::pin`, `unpin` and `pinned` do it from code);
  - outlines a template's instance in the application on a click in the template's list, and the template stays
    selected; a double click or Enter selects the instance;
  - shows the values in its list of changes as people read them (`164 px`, a color's swatch), no longer as JSON;
  - tells entities apart: by the names of their parts, and rows and columns by the first text in them;
  - says beside a field that has no effect what counts instead (the theme, the layout), and leads there;
  - shows more of the details: the render view is below the lists now (an arrangement you made stays),
    and there is one pair of Undo and Redo buttons, at the top;
  - saves a template from the details, where you changed it or applied a change to it;
  - has fewer buttons in the Templates tab: Duplicate and Delete are in the menu and on the keys, what
    there is for template groups folds away, and Save stands out while there is something to save;
  - says which number of a vector is which, and shows the keys in the trees' menu;
  - puts the handles around a small entity, not onto it;
  - adds widgets with **Add child**: controls such as a slider or a dropdown, a scroll area, tabs, a split pane;
  - shows by the pointer's shape what a handle does;
  - changes several entities at once: Ctrl+click and Shift+click in the trees select them, the details show what
    all have ("–" where values differ) and change it for all, and Delete, Duplicate, Copy, Cut, Paste and drags take
    all, each as one undo step; one frame around them moves, turns and scales them together;
  - lets all instances of a template follow while a handle is dragged in its preview;
  - previews Japanese, Chinese, Korean and icon fonts with characters they have, not with boxes.
- **Windows on ARM:** PLUM builds for it (preset `windows-arm64`), and releases have an SDK for it. No one has
  run a program with a window there yet.
- **Threads that post at the program's end** (`UiPoster`) no longer wake a window that is gone, and what they posted
  is destroyed on the UI thread. `setUiWakeup` returns when no thread is in the function it replaces.
- **New projects** come from the branch `release`, which has the latest release's templates:
  `nix flake init -t github:OneBit74/plum/release`.
- **`changesOf`** (and so **Revert all** and **Apply all** in the Inspector) leaves out what a widget gave its
  entity by itself.
- **Saving a variant** that changed an entity without a part name: the Inspector gives it one in the base and
  saves both (**Name parts**). `TemplateText::unnamed` and `TemplateSave::unnamed` name such entities.
- **Saving a template** keeps the comments of an entity that moved to another parent.
- **Native Wayland** (experimental): a minimized or covered window, or one on another workspace, no longer
  stops the program, which pauses when no window can be seen. Presenting does not wait for the screen there,
  `Application::run` does; a loop of your own waits with `IWindow::readyForFrame()`.

## 0.2.0 (2026-12-26)

The first public version.

- **Layout:** rows, columns and grids, with fixed, growing and percent sizes, scrolling and wrapping.
- **Widgets:** buttons, checkboxes, switches, radio groups, sliders, number and text fields, dropdowns,
  tabs, menus, trees, lists, tables, color pickers, split panes and docking.
- **Text:** drawn from its curves, with shaping, right-to-left scripts, fallback fonts, styled parts, links
  and input methods.
- **State and bindings,** keyed lists, undo, saved settings, animation, themes, templates and template
  files.
- **Desktop:** several native windows, system menu bar on macOS, file dialogs, drag and drop, screen
  readers.
- **Games:** gamepads, embedding into a bgfx renderer, UI in a texture, shaders of your own. The last
  three are experimental.
- **Systems:** macOS (Apple Silicon), Linux, Windows (x86_64) and the browser, there also
  with fingers.
- **Widget libraries:** `plum_widget_library`, a template to start from (`nix flake init -t ...#widgets`).
- **An Inspector** for development builds.
- **Testing:** `plum::testing::UiTest` uses a UI as a person would, without a window or a GPU.
- **A tutorial** of 23 lessons, and a guide.
