# What a UI is

This series teaches you to build programs with windows, buttons and text. You need a solid
understanding of C++: classes, templates, the standard library. You do not need to know anything
about user interfaces.

**After this lesson** you know the three ideas behind every UI: frames, events and state.

We build one program from the first line to the last, a to-do list. Here it is, finished. Try it:
type something, press Enter, tick a task, remove one.

<!-- demo: todo-app -->
<img src="images/todo-app.png" width="351" alt="The finished to-do app: a text field, an Add button and three tasks">
<!-- /demo -->

By the last lesson you will have written every part of it.

## A program that waits

A command-line tool runs from top to bottom: it reads its input, computes, prints and ends. A
program with a window does not know what comes next. The user may type, click, make the window
larger, or do nothing for an hour.

So the program is a loop. It waits until something happens, reacts, draws, and waits again:

```text
while the window is open:
    wait for something to happen
    react to it
    draw the window
```

This is the **frame loop**, and each round of it draws one **frame**: a complete picture of the
window. While something moves, the program draws a frame each time the screen refreshes, often 60
times a second or more. While nothing changes, it can sleep.

PLUM runs this loop for you. Your code has two jobs: say what is in the window, and say what should
happen when the user does something.

## Events

What happens is delivered to you as an **event**: a click on a button, a key press, a changed text.
You register a function for the events you care about, and PLUM calls it at the right moment. You
never ask "is the mouse button down right now?" in a loop of your own.

## State

The to-do list has to remember its tasks and which of them are done. What a program remembers is
its **state**.

The simplest way to use it causes trouble: a click adds a task to the list, then changes the text
"3 tasks left", then shows a button that was hidden. Every new feature has to remember every place
on the screen that it affects. Sooner or later one is forgotten, and the window shows something
that is no longer true.

It is easier to go in one direction only:

1. an event changes the state;
2. what you see follows from the state.

The code for a click then changes the state and nothing else.

## All three in a few lines

This is a program's worth of UI: a text and a button. Click it.

<!-- guide-example: counter -->
```cpp
const plum::State<int> count{0};

const flecs::entity label = plum::makeLabel(page, "");
plum::bindText(label, [count] {
  return "Clicked " + std::to_string(count.get()) + " times";
});

const flecs::entity button = plum::makeButton(page, "Click me");
button.observe<plum::Click>([count](plum::Click&) { count.set(count.get() + 1); });
```

<img src="images/counter.png" width="205" alt="A text that says how often the button below it was clicked">
<!-- /guide-example -->

You are not meant to know every name in it yet. Look for the three ideas:

- `count` is the **state**: a number that the UI can follow.
- `bindText` says what the text is, for any value of `count`. When `count` changes, PLUM calls the
  function again, and the next **frame** shows the new text.
- `observe` registers a function for an **event**, the click. It only changes `count`. It does not
  know that there is a text.

> `[count]` before a function's parameters is a **capture**: the function keeps its own copy of
> `count`. PLUM calls these functions much later, when the code around them has long finished, so
> they must not refer to its local variables. That is why you see `[count]` everywhere and never
> `[&count]`. A copy of a `State` still means the same number; lesson 7 says how.

## How the lessons work

Each lesson starts with what you will know after it and ends with something to try. The answers are
at the very end. All the C++ you see is compiled and tested, and most of it runs right beside the
text.

## Try it

You have no project yet, so do this one in your head: how would you add a second text that says
whether the number is even? Which lines of the click's code would you have to change?

In the [next lesson](02-first-window.md) you open a window of your own.

## Answer

<details>
<summary>A second text</summary>

You bind a second label to the same state. The click's code stays as it is, because it never knew
about the texts:

<!-- guide-example: second-text -->
```cpp
const plum::State<int> count{0};

const flecs::entity label = plum::makeLabel(page, "");
plum::bindText(label, [count] {
  return "Clicked " + std::to_string(count.get()) + " times";
});
const flecs::entity second = plum::makeLabel(page, "");
plum::bindText(second, [count] {
  return count.get() % 2 == 0 ? "That is an even number." : "That is an odd number.";
});

const flecs::entity button = plum::makeButton(page, "Click me");
button.observe<plum::Click>([count](plum::Click&) { count.set(count.get() + 1); });
```

<img src="images/second-text.png" width="266" alt="The counter with a second text that says whether the number is even">
<!-- /guide-example -->

</details>
