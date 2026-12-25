# An app for everyone

**After this lesson** your app can be used without a mouse and without seeing it.

Some people cannot see the screen, and a **screen reader** tells them what is there. Some cannot hold a
mouse still. Many simply prefer the keyboard. Most of what they need, PLUM does by itself. This
lesson is about the rest, which only you can know.

## Put the mouse away

Start the app and try to use it with the keyboard only:

- Tab goes to the next control, Shift+Tab back. A ring shows where you are.
- Enter or Space presses a button and ticks a checkbox.

Add a task, tick it, remove it. It works, until you remove a task. Its button had the focus,
and now it is gone. Your next Tab starts at the top of the window again. With twenty tasks, that is twenty
times too many.

The focus should go to a place that makes sense, here the button in the next row. This function finds
it. It belongs into the `namespace` without a name, above `makeRow`:

<!-- code: focus-next-function -->
```cpp
// Moves the focus to the button of the next row, or of the one before when there is none.
void focusNext(flecs::entity row) {
  flecs::entity next;
  bool passed = false;
  bool found = false;
  row.parent().children([&](flecs::entity other) {
    const flecs::entity remove = plum::part(other, "remove");
    if (other == row) {
      passed = true;
    } else if (remove.is_valid() && !found) {  // the list has other things in it, too
      next = remove;
      found = passed;  // the first after the row; until then, the last before it
    }
  });
  if (next.is_valid()) {
    plum::requestFocus(row.world(), next);
  }
}
```
<!-- /code -->

The scrollbar and the picture for the empty list are children of the list, too. They have no part
`remove`, so the function passes over them. And
in `makeRow`, one more handler for the button:

<!-- code: row-focus -->
```cpp
remove.observe<plum::Click>([row](plum::Click&) { focusNext(row); });
```
<!-- /code -->

An entity can have any number of handlers for the same event.

This is worth remembering: **whenever you delete what the user is working with, say where they are
next.**

## What a screen reader says

A screen reader does not see pixels. It gets a list of what is there: what each thing is, its name, its
state. Press the button to see that list for our app:

<!-- demo: read-aloud -->
<img src="images/read-aloud.png" width="351" alt="The to-do app, and a button that lists what a screen reader is told">
<!-- /demo -->

PLUM makes this list from the components: a `Checkbox` is a check box, and its label is its name.

Now imagine the row with two buttons that are both called "Remove". You see which belongs to which task.
Someone who hears "Remove, button" does not. Give the button a better name for the ear, in
`makeRow`:

<!-- code: row-names -->
```cpp
plum::bindWith<plum::Accessible>(remove, [task](plum::Accessible& said) {
  said.name = "Remove " + task.get().title;
});
```
<!-- /code -->

`Accessible` changes only what is said. On the screen it still says "Remove".

The text field has no label at all, only the grey hint, which goes away while you type. In
`buildTodo`, below the handler for `TitleEntered`:

<!-- code: field-name -->
```cpp
plum::part(bar, "field").set<plum::Accessible>({.name = "New task"});
```
<!-- /code -->

And when a task is added, the line at the bottom changes. You see that from the corner of your eye. To
have it read aloud as well, tell PLUM that this text is worth announcing. This goes below the line that
gives `left` its `LayoutItem`:

<!-- code: summary-live -->
```cpp
left.set<plum::Accessible>({.live = plum::AccessLive::Polite});
```
<!-- /code -->

`Polite` waits until the reader has finished its sentence.

## Connecting it

A last service passes the list on to the system. In `getServices()`, beside the other lines with
`.install`:

<!-- code: access-services -->
```cpp
.install(plum::getAccessibilityComponent)
```
<!-- /code -->

Add `plum::IAccessibility` to both lists of services. In `main()`, below the line with
`registerFontAssets`:

<!-- code: access-main -->
```cpp
ui.setAccessibility(services.get<plum::IAccessibility*>());
```
<!-- /code -->

It costs nothing while no screen reader runs.

Then listen to your app, at least once:

- macOS: Cmd+F5 starts and stops VoiceOver.
- Windows: Ctrl+Windows+Enter does the same for Narrator.
- Linux: Super+Alt+S for Orca, on a desktop such as GNOME.

On Windows and Linux, PLUM was only tested with programs that ask the same questions as a screen
reader. If something is wrong there, please tell us.

Close your eyes and add a task. You will notice at once what is missing. If the reader finds only an
empty window, `setAccessibility` is not called.

## Colors

About one man in twelve sees red and green differently. Do not let a color be the only sign of
something. A task that is done has a tick, not only another color. The names from the theme, such as
`TextOnAccent`, are chosen to be readable on their background. With your own colors, check that
yourself.

## Try it

- Make a round red dot that can be pressed, to choose a color. What does it need so that everybody can
  use it?
- Remove the last task in the list. Where does the focus go? And when it was the only one?

You changed quite a lot in the last lessons. Does everything still work? Trying it all by hand takes
longer each time, so in the [next lesson](22-testing.md) a program does it.

## Answers

<details>
<summary>A dot to press</summary>

<!-- guide-example: own-button -->
```cpp
const flecs::entity swatch = plum::spawn(
    page, plum::LayoutItem{plum::SizeRule::fixed(40), plum::SizeRule::fixed(40)},
    plum::surface(plum::ThemeColor::Danger, plum::ThemeRadius::Round),
    plum::Interactive{}, plum::Focusable{}, plum::Accessible{.name = "Red"});

const plum::State<int> chosen{0};
swatch.observe<plum::Click>([chosen](plum::Click&) { chosen.set(chosen.get() + 1); });
plum::bindText(plum::makeLabel(page, ""), [chosen] {
  return "Chosen " + std::to_string(chosen.get()) + " times";
});
```

<img src="images/own-button.png" width="207" alt="A red dot that can be pressed, and how often it was">
<!-- /guide-example -->

`Interactive` makes it react to the mouse, `Focusable` lets Tab reach it, and Enter and Space then press
it. Both together also make it a button for the screen reader. It only lacks a name, as there is no text
in it. `makeButton` and all of PLUM's controls bring everything along, so prefer them.

</details>

<details>
<summary>The last task</summary>

There is no row after it, so the focus goes to the row before: `next` still holds the last button that
was found. If it was the only task, nothing has the focus, and Tab begins with the text field. That is
a good place when the list is empty.

</details>
