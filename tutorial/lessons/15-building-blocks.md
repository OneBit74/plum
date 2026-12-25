# Your own building blocks

**After this lesson** you can give a name to things you build more than once, and `todo.cpp` is shorter.

Look for `rowLayout` in `todo.cpp`. Three places use it, and that is good: when the gap between things
changes, it changes everywhere. But it is only one component. Most things are made of several, always
the same ones together. The box around the tasks alone needs four.

## A bundle

A **bundle** is a struct whose members are components. Here is a card:

<!-- code: card-bundle -->
```cpp
struct Card : plum::Bundle {
  plum::LayoutContainer layout{.padding = glm::vec4{16}, .gap = 8};
  plum::LayoutItem item{.width = plum::SizeRule::fixed(220)};
  plum::Surface look = plum::surface(plum::ThemeColor::Surface,
                                     plum::ThemeRadius::Window);
};
```
<!-- /code -->

`spawn` takes it like a component and puts each member on the entity:

<!-- guide-example: cards -->
```cpp
const flecs::entity first = plum::spawn(page, Card{});
plum::makeLabel(first, "A card");

const flecs::entity wide =
    plum::spawn(page, Card{.item = {.width = plum::SizeRule::fixed(320)}});
plum::makeLabel(wide, "A wider card");
```

<img src="images/cards.png" width="416" alt="Two cards, the second one wider">
<!-- /guide-example -->

The values in the struct are the defaults. The second card names `item` and gives it another value, as
with any struct.

Be careful with one thing. You replace a member **as a whole**. With `Card{.layout = {.gap = 20}}` the
padding would be gone, because the new `LayoutContainer` says nothing about it. If you need that
often, make a second bundle.

> `struct Card : plum::Bundle` means that `Card` inherits from `plum::Bundle`. That struct is empty.
> It is only a mark that tells `spawn` to take `Card` apart instead of storing it as a component.

> `plum::Surface` is what `plum::surface()` returns, so you have used bundles since lesson 4.

## A function

A bundle describes one entity. When you need several, such as a card with a heading in it, write a
function. You have done that too: `makeRow` is one.

<!-- code: card-function -->
```cpp
// A card with a heading. Returns the card, so that the caller can put more into it.
flecs::entity makeCard(flecs::entity parent, const std::string& title) {
  const flecs::entity card = plum::spawn(parent, Card{});
  plum::makeLabel(card, title, 20.0F);
  return card;
}
```
<!-- /code -->

<!-- guide-example: card-function-use -->
```cpp
const flecs::entity today = makeCard(page, "Today");
plum::makeLabel(today, "Water the plants");
const flecs::entity tomorrow = makeCard(page, "Tomorrow");
plum::makeLabel(tomorrow, "Call Ada");
```

<img src="images/card-function-use.png" width="316" alt="Two cards with the headings Today and Tomorrow">
<!-- /guide-example -->

Take the parent as the first parameter and return the entity, as PLUM's own `makeButton` does. Then the
caller decides where it goes and what else it gets.

So the rule is short: **one entity, a bundle; several, a function.**

## In the app

Two bundles go into the `namespace` without a name in `todo.cpp`. The first takes the place of
`rowLayout`, which you can delete:

<!-- code: bundle-row -->
```cpp
// Things beside each other, on one line.
struct Row : plum::Bundle {
  plum::LayoutContainer layout{.direction = plum::LayoutDirection::Row, .gap = 8,
                               .align = plum::LayoutAlign::Center};
};
```
<!-- /code -->

Write `Row{}` wherever `rowLayout` was. The second is the box around the tasks:

<!-- code: bundle-list -->
```cpp
// The box around the tasks. It takes the room that is left, and scrolls.
struct TaskList : plum::Bundle {
  plum::LayoutContainer layout{.padding = glm::vec4{10}, .gap = 6,
                               .align = plum::LayoutAlign::Stretch};
  plum::LayoutItem item{.width = plum::SizeRule::grow(),
                        .height = plum::SizeRule::grow(), .minSize = {0, 120}};
  plum::Surface look = plum::surface(plum::ThemeColor::Surface,
                                     plum::ThemeRadius::Control);
  plum::ScrollContainer scroll;
};
```
<!-- /code -->

In `buildTodo`, the long `spawn` for `list` becomes one line:

<!-- code: bundle-list-use -->
```cpp
const flecs::entity list = plum::spawn(parent, TaskList{});
```
<!-- /code -->

Build and start it. Nothing should look different. If the tasks are missing, `list` may still be made
the old way as well, below or above the new one.

Now read `buildTodo` once more. It says what is in the window, and no longer how a list is built. That is
what names are for. Do not make a bundle for everything, though. A thing you build only once is easier
to read where it is used.

## Try it

- Make a bundle `Hint` for a small, dim text, and use it for the line "Tick a task when it is done."
- Make an `UrgentCard`: a card with a red outline. Can a bundle be in a bundle?

Bundles and functions make things. Once made, a thing no longer knows where it came from. In the
[next lesson](16-templates.md) it does.

## Answers

<details>
<summary>A hint</summary>

<!-- code: hint-bundle -->
```cpp
struct Hint : plum::Bundle {
  plum::TextVisual text{.size = 13};
  plum::Themed theme{.text = plum::ThemeColor::TextDim};
};
```
<!-- /code -->

<!-- guide-example: hint-use -->
```cpp
plum::spawn(page, Hint{.text = {.text = "Tick a task when it is done.", .size = 13}});
```

<img src="images/hint-use.png" width="263" alt="A line of small, dim text">
<!-- /guide-example -->

`.size` stands there twice. The text is a member of `TextVisual`, so naming `text` replaces the whole
component, and the size with it. This is a case for a function `makeHint(parent, text)`: it would need
only the text.

</details>

<details>
<summary>An urgent card</summary>

Yes, a bundle can hold others:

<!-- code: urgent-card -->
```cpp
struct UrgentCard : plum::Bundle {
  Card card;
  plum::BorderVisual border{.width = 2};
};
```
<!-- /code -->

<!-- guide-example: urgent-card-use -->
```cpp
const flecs::entity card = plum::spawn(page, UrgentCard{});
card.ensure<plum::Themed>().border = plum::ThemeColor::Danger;
plum::makeLabel(card, "Pay the rent");
```

<img src="images/urgent-card-use.png" width="316" alt="A card with a red outline">
<!-- /guide-example -->

The card brings a `Themed` already. A second one in `UrgentCard` would replace it, and the color of the
card with it. So this changes one member afterwards: `ensure` gives you the component to write to.

</details>
