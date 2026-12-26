# Template files and the Inspector

**After this lesson** you change how the app looks while it runs, without building it again, and
it gets a new look.

Until now, every change of a color or a gap meant: edit, build, start, look. You need many such small
steps until something looks right. This lesson makes them short.

Change something in this file, for example the text, `.size` or `Accent` to `Danger`:

<!-- demo: live-template -->
<img src="images/live-template.png" width="416" alt="A template file in a text field, and below it two instances of it">
<!-- /demo -->

If you make a mistake, a message names the line, and the last good version stays.

## A template as a file

A template can be written in a file that ends in `.plum`. Make a file `task_row.plum` in the folder
`templates` of your project:

<!-- code: first_task_row -->
```cpp
// PLUM template 1
// A task: a checkbox with its title and a button to remove it. Its code is in todo.cpp.
node("TaskRow",
  LayoutContainer{.direction = LayoutDirection::Row, .gap = 8,
                  .align = LayoutAlign::Center},
  node("box", Checkbox{}),
  node("remove",
    LayoutContainer{.direction = LayoutDirection::Row, .padding = {8, 3, 8, 3}},
    LayoutItem{.shrink = 0, .pushToEnd = true},
    BoxVisual{},
    Themed{.box = ThemeColor::Raised, .interactive = true,
           .radius = ThemeRadius::Control},
    Interactive{}, Focusable{}, Button{}, link<&Button::label>("removeText"),
    node("removeText", TextVisual{.text = "Remove", .size = 13},
      Themed{.text = ThemeColor::Text}, WidgetPart{})))
```
<!-- /code -->

It says the same as `makeTemplates` did:

- The first line is needed. It names the version of the format.
- `node` is an entity. Its name is a `Part`, that of the outermost one the name of the template.
- In a node are its components, as in C++, and then its children.
- A file has values only, no functions of C++. So the row says in full what `rowLayout()` returns.
- For the same reason a button is written out here: what `makeButton` does for you in C++ is several components and a
  label. `link` tells the button which entity is its label, and `WidgetPart` marks that label as a piece
  of the button, so that the Inspector does not list it on its own.

The second file is `add_bar.plum`:

<!-- code: first_add_bar -->
```cpp
// PLUM template 1
// Where a new task is typed. What it does is the behavior "add-bar" in todo.cpp.
node("AddBar",
  LayoutContainer{.direction = LayoutDirection::Row, .gap = 8,
                  .align = LayoutAlign::Center},
  Behaviors{.names = {"add-bar"}},
  node("field",
    TextField{.placeholder = "What needs to be done?"},
    LayoutItem{.width = SizeRule::grow()}),
  node("add",
    LayoutContainer{.direction = LayoutDirection::Row, .padding = {14, 6, 14, 6}},
    BoxVisual{},
    Themed{.box = ThemeColor::Accent, .interactive = true,
           .radius = ThemeRadius::Control},
    Interactive{}, Focusable{}, Button{}, link<&Button::label>("addText"),
    node("addText", TextVisual{.text = "Add", .size = 15},
      Themed{.text = ThemeColor::TextOnAccent}, WidgetPart{})))
```
<!-- /code -->

The format is a small part of C++. That has two advantages. Your editor knows it, and the compiler checks
it: the files are compiled into your program, and a wrong name is an error with its line. Nobody has to
ship the files with the program.

There are no variables and no function calls in it. A template file only says how something looks. What
it does stays in the behaviors.

## Using the files

The template of your project came with a file `counter.plum`. Delete it, the app does not need it. In
`CMakeLists.txt`, the line `plum_add_templates(my_app templates)` compiles all files of the folder. It
also makes a header, so add `#include "my_app_templates.hpp"` to `main.cpp`.

Delete `makeTemplates`, and replace the calls of `registerBehaviors` and `makeTemplates` in `main()` by
this:

<!-- code: templates-main -->
```cpp
  todo::registerBehaviors(world);
  for (const auto& problem : plum::defineTemplates(world, my_app_templates())) {
    std::fprintf(stderr, "%s: %s\n", problem.file.c_str(), problem.message.c_str());
  }
#ifndef NDEBUG
  plum::dev::watchTemplates(world, my_app_templates());
#endif
```
<!-- /code -->

`defineTemplates` makes the templates and returns what went wrong. `watchTemplates` looks for
changes in the files from then on.

> The compiler sees what is between `#ifndef NDEBUG` and `#endif` only in a debug build. CMake defines
> `NDEBUG` for the preset `release`. Tools for you do not belong in the program that others get.

Build the program and start it. Leave it running. Change `.gap = 8` in `task_row.plum` to 30 and save:
the rows change at once.

If nothing happens, look into the terminal. A mistake in the file is printed there with its line.

## A new look

The app looks much as it did in lesson 11. Now that its look is in two files, you can change it without
touching the code. Leave the app running, and replace all of `task_row.plum` by this:

<!-- code: task_row -->
```cpp
// PLUM template 1
// A task: a card with a checkbox and a button to remove it. Its code is in todo.cpp.
node("TaskRow",
  LayoutContainer{.direction = LayoutDirection::Row, .padding = {14, 10, 8, 10}, .gap = 8,
                  .align = LayoutAlign::Center},
  BoxVisual{},
  Themed{.box = ThemeColor::Raised, .radius = ThemeRadius::Window},
  node("box", Checkbox{.textSize = 16}),
  node("remove",
    LayoutContainer{.direction = LayoutDirection::Row, .padding = {8, 3, 8, 3}},
    LayoutItem{.shrink = 0, .pushToEnd = true},
    BoxVisual{},
    Themed{.box = ThemeColor::Raised, .interactive = true,
           .radius = ThemeRadius::Control},
    Interactive{}, Focusable{}, Button{}, link<&Button::label>("removeText"),
    node("removeText", TextVisual{.text = "Remove", .size = 13},
      Themed{.text = ThemeColor::Text}, WidgetPart{})))
```
<!-- /code -->

Save it, and look at the app. Every task is a card now:

- The row has a `BoxVisual` and a `Themed`, so it has a background with round corners. `.padding` keeps
  the content away from its edge.
- The title is a little larger, because it is what people read.
- The button **Remove** is as it was. But it has the same color as the card behind it, so you only
  see its shape when the mouse is over it. Before, every row had a button that was easier to see than
  the task.

Then replace `add_bar.plum`:

<!-- code: add_bar -->
```cpp
// PLUM template 1
// Where a new task is typed. What it does is the behavior "add-bar" in todo.cpp.
node("AddBar",
  LayoutContainer{.direction = LayoutDirection::Row, .padding = {10, 6, 6, 6}, .gap = 8,
                  .align = LayoutAlign::Center},
  BoxVisual{},
  Themed{.box = ThemeColor::Field, .radius = ThemeRadius::Round},
  Behaviors{.names = {"add-bar"}},
  node("field",
    TextField{.placeholder = "What needs to be done?"},
    LayoutItem{.width = SizeRule::grow()}),
  node("add",
    LayoutContainer{.direction = LayoutDirection::Row, .padding = {18, 7, 18, 7}},
    BoxVisual{},
    Themed{.box = ThemeColor::Accent, .interactive = true,
           .radius = ThemeRadius::Round},
    Interactive{}, Focusable{}, Button{}, link<&Button::label>("addText"),
    node("addText", TextVisual{.text = "Add", .size = 15},
      Themed{.text = ThemeColor::TextOnAccent}, WidgetPart{})))
```
<!-- /code -->

The bar has the color `Field`, like the text field in it. So the two look like one large field, with the
button inside. `ThemeRadius::Round` makes the ends as round as they can be.

Here is the result. The switch changes between the first files and the new ones:

<!-- demo: new-look -->
<img src="images/new-look.png" width="411" alt="The to-do app with a card for every task, and a switch back to the first files">
<!-- /demo -->

Nobody told `makeRow` or the behavior about it. They look for `box`, `remove`, `field` and `add`, and
those parts are still there. That is what separating the look from the code was for.

## The Inspector

Often you do not know which value you have to change. For that there is the **Inspector**, a window that
looks into your running program. It needs a little more in `main()`, before the lines above:

<!-- code: inspector-main -->
```cpp
  auto* windows = services.get<plum::IWindowSystem*>();
  ui.setWindowSystem(windows, window);  // the Inspector has a window of its own
  app->setWindowSystem(windows);
  plum::setUiWakeup(world, [window] { window->wake(); });
#ifndef NDEBUG
  plum::dev::install(ui);  // F12 opens it
#endif
```
<!-- /code -->

`IWindowSystem` is a service that opens more windows. Add `plum::IWindowSystem` to both lists of
services, as you did with the store in lesson 13.

> The function given to `setUiWakeup` wakes the program when a file changed. It sleeps while nothing
> happens, as you asked for with `setOnDemand` in lesson 2.

Build the app, start it, and press **F12** in its window. On many laptops, you have to hold Fn as well.
If nothing happens, check that you built the preset `debug`: the Inspector is not in a release build. It
is not in this tutorial's web page either. Then try this:

1. Click a row in the app. The Inspector shows the entity, its parents and all its components.
2. Change a number in its `LayoutContainer`. Only this row changes, as it has a value of its own now.
3. Take it back with the button **Undo**.
4. Open the tab **Templates**, choose `TaskRow` and change the same number there. Now all rows follow.
5. Press **Save**. The new value is in `task_row.plum`, and your comments are still there.

While the Inspector is open, clicks in the app select things instead of pressing them. The switch
"Select in the application" turns that off.

The Inspector is also the quickest way to learn. When you wonder how something in PLUM is built, open
it and look.

## Try it

- Move the button **Remove** to the left of the checkbox, without touching a C++ file.
- Rename the part `box` in the file to `tick`, and save. What happens, and why?

Next, [Animation](20-animation.md): the rows come and go too suddenly.

## Answers

<details>
<summary>The button on the left</summary>

Move the whole `node("remove", ...)` above `node("box", ...)`, and mind the commas. Then remove
`.pushToEnd = true`, which would push the button to the right again, and the checkbox with it.
The code still finds both parts by name and does not care about their order.

</details>

<details>
<summary>A renamed part</summary>

The rows that exist go on working. But for a new one, `makeRow` asks for `"box"` and finds nothing: the
program crashes when you add the next task. The names of the parts are the agreement between file and
code, so change both together. A behavior is more careful: it does not run and says which part is
missing.

</details>
