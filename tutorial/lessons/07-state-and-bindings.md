# State and bindings

The to-do app shows the same fact in several places: a task has a tick, the count below goes down,
and a button to remove what is done appears. This lesson keeps them in step.

**After this lesson** you can store what your program knows in one place and let the screen follow.

## One value, many places

A `plum::State` holds a value. A **binding** connects it to something on the screen. Click either
control:

<!-- guide-example: done-state -->
```cpp
const plum::State<bool> done{false};

const flecs::entity box = plum::spawn(page, plum::Checkbox{.label = "Water the plants"});
plum::bind(box, &plum::Checkbox::checked, done);

const flecs::entity toggle =
    plum::spawn(page, plum::ToggleSwitch{.label = "The same task"});
plum::bind(toggle, &plum::ToggleSwitch::on, done);

const flecs::entity label = plum::makeLabel(page, "");
plum::bindText(label, [done] { return done.get() ? "Done" : "Still to do"; });
```

<img src="images/done-state.png" width="242" alt="A checkbox, a switch and a text that say the same">
<!-- /guide-example -->

Nobody wrote code that copies the tick to the switch. Both are bound to `done`.

- `bind` connects a member of a component with a state, in both directions. When the user ticks the
  box, `done` changes. When `done` changes, the box follows.
- `bindText` goes in one direction: the text is whatever the function returns.

> `&plum::Checkbox::checked` is a **pointer to a member**. It does not point into one checkbox. It
> says "the member `checked`", and `bind` uses it on the entity you give it.

## How does it know?

Look at the function for the text again. You never said that it depends on `done`. PLUM notices: while
the function runs, each `get()` is written down. When one of those states changes, the function runs
again. So a function that reads two states follows both:

<!-- guide-example: tasks-left -->
```cpp
const plum::State<bool> plants{false};
const plum::State<bool> rent{true};

plum::bind(plum::spawn(page, plum::Checkbox{.label = "Water the plants"}),
           &plum::Checkbox::checked, plants);
plum::bind(plum::spawn(page, plum::Checkbox{.label = "Pay the rent"}),
           &plum::Checkbox::checked, rent);

const flecs::entity left = plum::makeLabel(page, "", 0, plum::ThemeColor::TextDim);
plum::bindText(left, [plants, rent] {
  const int count = (plants.get() ? 0 : 1) + (rent.get() ? 0 : 1);
  return count == 0 ? std::string{"Nothing to do"} : std::to_string(count) + " left";
});

const flecs::entity again = plum::makeButton(page, "Start again");
plum::bindShown(again, [plants, rent] { return plants.get() || rent.get(); });
again.observe<plum::Click>([plants, rent](plum::Click&) {
  plants.set(false);
  rent.set(false);
});
```

<img src="images/tasks-left.png" width="237" alt="Two tasks, a line that says how many are left, and a button that appears when one is done">
<!-- /guide-example -->

`bindShown` hides an entity while its function returns `false`. Tick and untick the tasks: the count
and the button follow, and the click's code mentions neither.

This is the rule from lesson 1 in practice: **the click changes the state, and what you see follows
from it.** When you catch yourself changing a label in a click handler, ask which state is missing.

## Copies that share

The functions capture `[plants, rent]` by value, and still all of them see the same tasks. A `State`
is a handle, like a `std::shared_ptr`: a copy refers to the same value. It lives as long as somebody
has a copy, so a state made in `buildScene` lives on in the functions that captured it.

That also explains why you can call `set` on a `const` state: only the handle is constant.

## When it does not follow

If something on the screen shows an old value, it is almost always one of these:

- The function reads an ordinary variable. PLUM only notices states.
- The value was read outside the function: `[text = done.get()]` captures what it was at that moment.
  Read it inside.
- The function reads with `peek()`. That gives you the value too, but on purpose without following
  it.

## Try it

- Extend the counter from lesson 1 by a button that sets it back to 0. It should only be there when
  there is something to set back.
- Bind a `plum::Slider` to a `State<float>`, and show its value as text.

A state can hold any type, a list of tasks too. Before that, the user needs a way to type one: the
[next lesson](08-text-fields-and-keyboard.md) is about text fields.

## Answers

<details>
<summary>Setting the counter back</summary>

<!-- guide-example: reset-counter -->
```cpp
const plum::State<int> count{0};

plum::bindText(plum::makeLabel(page, ""), [count] {
  return "Clicked " + std::to_string(count.get()) + " times";
});
plum::makeButton(page, "Click me").observe<plum::Click>([count](plum::Click&) {
  count.set(count.get() + 1);
});

const flecs::entity reset = plum::makeButton(page, "Reset");
reset.observe<plum::Click>([count](plum::Click&) { count.set(0); });
plum::bindShown(reset, [count] { return count.get() > 0; });
```

<img src="images/reset-counter.png" width="205" alt="A counter with a button to count; the reset button appears after the first click">
<!-- /guide-example -->

</details>

<details>
<summary>The slider</summary>

A slider has no size of its own. Give it a width, and a small height for its track:

<!-- guide-example: slider-text -->
```cpp
const plum::State<float> volume{50.0F};

const flecs::entity slider =
    plum::spawn(page, plum::Slider{.min = 0, .max = 100},
                plum::LayoutItem{plum::SizeRule::fixed(200), plum::SizeRule::fixed(6)});
plum::bind(slider, &plum::Slider::value, volume);

plum::bindText(plum::makeLabel(page, ""), [volume] {
  return "Volume: " + std::to_string(static_cast<int>(volume.get())) + " %";
});
```

<img src="images/slider-text.png" width="296" alt="A slider and a text with its value">
<!-- /guide-example -->

</details>
