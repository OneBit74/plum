# Animation

**After this lesson** rows open when they come and close when they go.

Add a task here, remove one, and take that back:

<!-- demo: animated-todo -->
<img src="images/animated-todo.png" width="375" alt="The to-do app with three tasks">
<!-- /demo -->

## What movement is good for

When a row is suddenly gone, the user has to compare what they see with what they remember: which one was
it? A short movement answers that. It shows **what** changed and **where**.

That is the only reason you need, and it also tells you when to stop. Keep it short, between 0.1 and
0.3 seconds. Nobody should wait for it. Do not move things that did not change.

## From one value to another

An animation changes one member of a component over time. You say which member, to what value, and how
long it takes:

<!-- guide-example: a-tween -->
```cpp
const flecs::entity box = plum::spawn(
    page, plum::LayoutItem{plum::SizeRule::fixed(60), plum::SizeRule::fixed(60)},
    plum::surface(plum::ThemeColor::Accent, plum::ThemeRadius::Control));

plum::makeButton(page, "Pop").observe<plum::Click>([box](plum::Click&) {
  plum::animate(box, plum::Tween{.field = plum::field(&plum::Transform2D::scale),
                                 .to = glm::vec2{1, 1}, .from = glm::vec2{0, 0},
                                 .seconds = 0.4F, .ease = plum::ease::outBack});
});
```

<img src="images/a-tween.png" width="156" alt="A box and a button that lets it pop up">
<!-- /guide-example -->

`field(&plum::Transform2D::scale)` names the member. A `Tween` goes from one value to another; without
`from`, it starts at the current one. `ease` says how: `outBack` goes a little too far and comes back.

You do not write a loop for this and you do not wait. `animate` returns at once, and PLUM changes the
value a little in each frame.

> The word comes from drawn films: the frames **in between** two drawings.

## Following a value

The second way fits states better. A `Transition` stays on an entity and watches a member. When it
changes, for whatever reason, it does not jump but moves there:

<!-- guide-example: a-transition -->
```cpp
const flecs::entity box = plum::spawn(
    page, plum::LayoutItem{plum::SizeRule::fixed(120), plum::SizeRule::fixed(40)},
    plum::BoxVisual{.color = {0.25F, 0.65F, 0.35F, 1}, .cornerRadii = glm::vec4{8}});
plum::animate(box, plum::Transition{.field = plum::field(&plum::BoxVisual::color)});

const plum::State<bool> red{false};
plum::bindWith<plum::BoxVisual>(box, [red](plum::BoxVisual& shown) {
  shown.color = red.get() ? glm::vec4{0.8F, 0.25F, 0.2F, 1}
                          : glm::vec4{0.25F, 0.65F, 0.35F, 1};
});
plum::makeButton(page, "Change").observe<plum::Click>([red](plum::Click&) {
  red.set(!red.get());
});
```

<img src="images/a-transition.png" width="216" alt="A green box and a button that changes its color">
<!-- /guide-example -->

The binding knows nothing about it. Press the button twice quickly: the color turns around where it is.

## What you cannot animate

The place and size of things in a container belong to the layout. It would set them again in the next
frame. Animate what the layout does not touch: `scale`, `rotation` and colors.

When the layout itself moves things, for example the rows below one that you remove, it can do so step by step.
Give the container a `plum::LayoutTransition{}`, and what is in it moves to its new place, and grows or shrinks
to its new size, in a quarter of a second instead of jumping.

The colors of `Themed` belong to the theme in the same way. That is why the box above has a color in
numbers.

## Rows that open

In `makeRow`, a new row starts flat and grows to its full height. Add this above the handler of
`remove`:

<!-- code: row-enters -->
```cpp
const plum::AnimatedField scale = plum::field(&plum::Transform2D::scale);
plum::animate(row, plum::Tween{.field = scale, .to = glm::vec2{1, 1},
                               .from = glm::vec2{1, 0}, .seconds = 0.2F});
```
<!-- /code -->

## Rows that close

Going is harder than coming. When the task is removed from the list, `bindEach` deletes its row at once,
and there is nothing left to move. So the order has to change: first the movement, then the removal.

When an animation ends, PLUM emits `AnimationFinished` on the entity. Replace the handler of `remove`
by these two:

<!-- code: row-leaves -->
```cpp
remove.observe<plum::Click>([row, scale](plum::Click&) {
  plum::animate(row, plum::Tween{.field = scale, .to = glm::vec2{1, 0},
                                 .seconds = 0.15F});
});
row.observe<plum::AnimationFinished>(
    [tasks, task, &history](flecs::entity self, plum::AnimationFinished&) {
      if (self.get<plum::Transform2D>().scale.y == 0) {  // not when it came in
        plum::recordChange(history, "remove", tasks, [&] {
          removeTask(tasks, task.get().id);
        });
      }
    });
```
<!-- /code -->

The click only starts the animation. The second handler removes the task when it is over. It is also
called when the row has come in, so it looks at the scale to tell the two apart. An animation ends
exactly on its last value, which makes comparing with 0 safe here.

Build it and remove a task. If the row closes but the task comes back with the next change, the
second handler is missing.

"Remove done" still removes its rows at once. Undo needs no extra code: the task comes back, so
`bindEach` makes a new row, and that one opens.

## Try it

- Make a red dot that grows and shrinks forever, for something that needs attention. Look for `repeat`
  and `yoyo`.
- What happens when somebody clicks Remove twice, quickly?

So far you used the app with your eyes and a mouse. Not everybody has both. See
[An app for everyone](21-for-everyone.md).

## Answers

<details>
<summary>A dot that pulses</summary>

`.repeat = -1` means forever, and `.yoyo` lets every second run go backwards:

<!-- guide-example: pulse -->
```cpp
const flecs::entity dot = plum::spawn(
    page, plum::LayoutItem{plum::SizeRule::fixed(16), plum::SizeRule::fixed(16)},
    plum::surface(plum::ThemeColor::Danger, plum::ThemeRadius::Round));
plum::animate(dot, plum::Tween{.field = plum::field(&plum::Transform2D::scale),
                               .to = glm::vec2{1.4F, 1.4F}, .seconds = 0.6F,
                               .repeat = -1, .yoyo = true});
```

<img src="images/pulse.png" width="112" alt="A red dot">
<!-- /guide-example -->

Use this rarely. Something that never stops moving draws the eye all the time, and it keeps the
computer busy: the program can no longer sleep between two events.

</details>

<details>
<summary>Two clicks</summary>

The second click starts the animation again, from where the row is now. A new animation of the same
member replaces the old one. So the row takes a moment longer, `AnimationFinished` comes once, and one
task is removed.

</details>
