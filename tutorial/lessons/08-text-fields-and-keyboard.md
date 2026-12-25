# Text fields and the keyboard

**After this lesson** the user can type a task and add it, with the mouse or with the keyboard alone.

## A text field

`TextField` gives you a complete one: a cursor, selection, copy and paste, undo. You bind its `text`
like any other member:

<!-- guide-example: a-field -->
```cpp
const plum::State<std::string> name{""};

const flecs::entity field =
    plum::spawn(page, plum::TextField{.placeholder = "Your name"},
                plum::LayoutItem{.width = plum::SizeRule::fixed(220)});
plum::bind(field, &plum::TextField::text, name);

plum::bindText(plum::makeLabel(page, ""), [name] {
  return name.get().empty() ? std::string{"Who are you?"} : "Hello, " + name.get();
});
```

<img src="images/a-field.png" width="316" alt="A text field, and below it a greeting">
<!-- /guide-example -->

The `placeholder` is the gray text that shows while the field is empty. Say there what to type.

A field gets its width from its `LayoutItem`. It does not grow with the text, because everything
beside it would move while you type.

## Adding on Enter

The field sends the event `TextSubmitted` when the user presses Enter. A button beside it should do
exactly the same, so write the work once and use it twice:

<!-- guide-example: add-a-task -->
```cpp
const plum::State<std::string> last{"nothing yet"};

const flecs::entity row = plum::spawn(
    page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8,
                                .align = plum::LayoutAlign::Center});
const flecs::entity field =
    plum::spawn(row, plum::TextField{.placeholder = "What needs to be done?"},
                plum::LayoutItem{.width = plum::SizeRule::fixed(220)});
const flecs::entity add =
    plum::makeButton(row, "Add", {.role = plum::ThemeColor::Accent});

const auto addTask = [field, last] {
  const std::string typed = field.get<plum::TextField>().text;
  if (typed.empty()) {
    return;
  }
  last.set(typed);
  field.ensure<plum::TextField>().text.clear();
  field.modified<plum::TextField>();
};
field.observe<plum::TextSubmitted>([addTask] { addTask(); });
add.observe<plum::Click>([addTask](plum::Click&) { addTask(); });

plum::bindText(plum::makeLabel(page, ""), [last] { return "Added: " + last.get(); });
```

<img src="images/add-a-task.png" width="381" alt="A text field with an Add button, and a line for the last task added">
<!-- /guide-example -->

Two things are new:

- `get` reads a component, here to find out what was typed.
- `ensure` gives you a component to change **one** member of it. `set` would replace the whole
  component, placeholder included. After a change through `ensure`, call `modified`, so that PLUM
  knows about it.

If you forget `modified`, you may see the change late or not at all. That is the first thing to check
when a change does not show.

`addTask` is a function in a variable. Both handlers capture it, and with it the field and the state
it captured itself.

## Focus

Where does a key go when there are three text fields? To the one that has the **focus**. A click
gives a field the focus, and the Tab key moves it to the next control. Press Tab a few times in this
page: a ring shows where the focus is.

Enter or Space on a focused button is a click. So a program made of PLUM's controls works without a
mouse, and you wrote no code for that. Some people cannot use a mouse and depend on it.

The tag `Focusable` makes an entity of your own part of this. Give it one whenever you give it
`Interactive`, unless there is another way to do the same thing with the keyboard.

## Keys of your own

A key press is an event, `KeyInput`. It goes to the entity with the focus and then bubbles up, like a
click. Click into the field and press Escape:

<!-- guide-example: escape-clears -->
```cpp
const flecs::entity field =
    plum::spawn(page, plum::TextField{.text = "Press Escape in here"},
                plum::LayoutItem{.width = plum::SizeRule::fixed(220)});

field.observe<plum::KeyInput>([](flecs::entity self, plum::KeyInput& input) {
  if (input.event.key != plum::Key::Escape ||
      input.event.action != plum::KeyAction::Press) {
    return;
  }
  self.ensure<plum::TextField>().text.clear();
  self.modified<plum::TextField>();
  input.handled = true;
});
```

<img src="images/escape-clears.png" width="316" alt="A text field that Escape empties">
<!-- /guide-example -->

`event.action` tells a press from a release. Without that check the handler would run twice, once for
each. `handled` says that the key is used up.

To hear a key wherever the focus is, observe the root of your scene: every key that nobody used
arrives there.

## Try it

- Make a button that empties a field and gives it the focus back, so that the user can go on typing.
  `plum::requestFocus(world, entity)` moves the focus, and `entity.world()` gives you the world.
- Show how many characters still fit into a field of at most 20. `TextField` has a member
  `maxLength`.

You can now get one task from the user. The [next lesson](09-lists-and-scrolling.md) keeps all of
them.

## Answers

<details>
<summary>Emptying the field</summary>

<!-- guide-example: focus-again -->
```cpp
const flecs::entity field =
    plum::spawn(page, plum::TextField{.text = "Something to delete"},
                plum::LayoutItem{.width = plum::SizeRule::fixed(220)});
const flecs::entity clear = plum::makeButton(page, "Clear");

clear.observe<plum::Click>([field](plum::Click&) {
  field.ensure<plum::TextField>().text.clear();
  field.modified<plum::TextField>();
  plum::requestFocus(field.world(), field);
});
```

<img src="images/focus-again.png" width="316" alt="A text field and a button that empties it and goes back to it">
<!-- /guide-example -->

A click on the button takes the focus away from the field, as with any button. `requestFocus` brings
it back.

</details>

<details>
<summary>Characters left</summary>

<!-- guide-example: characters-left -->
```cpp
const plum::State<std::string> title{""};

const flecs::entity field =
    plum::spawn(page, plum::TextField{.placeholder = "At most 20 characters",
                                      .maxLength = 20},
                plum::LayoutItem{.width = plum::SizeRule::fixed(220)});
plum::bind(field, &plum::TextField::text, title);

plum::bindText(plum::makeLabel(page, "", 13.0F, plum::ThemeColor::TextDim), [title] {
  return std::to_string(20 - title.get().size()) + " left";
});
```

<img src="images/characters-left.png" width="316" alt="A text field and how many characters still fit">
<!-- /guide-example -->

This count is wrong for some languages. `size()` counts bytes, and a letter such as "ü" has two of
them. `maxLength` counts characters. For English text there is no difference.

</details>
