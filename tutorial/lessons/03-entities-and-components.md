# Entities and components

In the last lesson you put two texts on a page. This lesson shows what they are made of. Everything
else in a PLUM window is made the same way.

## Things and their properties

You might expect a class for each kind of thing on the screen: a `Button` that inherits from
`Widget`, with virtual functions. PLUM does it differently, in a way that games often use:

- An **entity** is one thing on the screen: a box, a text, a button. By itself it is only a number.
- A **component** is a plain struct with some of its properties: a color, a size, a text. You put
  components on an entity.
- A **system** is code that looks for entities with certain components and does something with them,
  each frame. PLUM brings the systems. One of them draws a box for every entity with a `BoxVisual`.

This is an **entity component system**, ECS for short. PLUM uses the library
[flecs](https://www.flecs.dev/flecs/) for it, which is why entities have the type `flecs::entity`.

## Your first entity

`plum::spawn` makes an entity. It takes the entity to put it into, and then any number of
components:

<!-- guide-example: a-box -->
```cpp
plum::spawn(page,
            plum::LayoutItem{plum::SizeRule::fixed(160), plum::SizeRule::fixed(64)},
            plum::BoxVisual{.color = {0.55F, 0.36F, 0.96F, 1.0F}});
```

<img src="images/a-box.png" width="960" alt="A violet box">
<!-- /guide-example -->

This entity has two components. `LayoutItem` says how large it is, 160 by 64 pixels. `BoxVisual`
gives it a color: red, green, blue and opacity, each from 0 to 1.

Take the `BoxVisual` away and the entity still takes up its space, but there is nothing to see.
**What an entity has decides what it is.**

## Adding a component

`spawn` returns the entity. Keep it, and you can give it more components at any time with `set`:

<!-- guide-example: more-components -->
```cpp
const flecs::entity box =
    plum::spawn(page,
                plum::LayoutItem{plum::SizeRule::fixed(160), plum::SizeRule::fixed(64)},
                plum::BoxVisual{.color = {0.55F, 0.36F, 0.96F, 1.0F},
                                .cornerRadii = glm::vec4{12}});
box.set<plum::BorderVisual>({.width = 3, .color = {1.0F, 0.8F, 0.3F, 1.0F}});
```

<img src="images/more-components.png" width="960" alt="The violet box with round corners and a yellow outline">
<!-- /guide-example -->

The corners are a property of the box, so they are in `BoxVisual`. The outline is a component of its
own, because a text or an image can have one too.

`set` also replaces: when the entity already has that component, it gets the new value. The next
frame shows it.

> An entity is a small handle, like an `int`. Copy it freely, and pass it by value.

## A tree

Every entity in a window has a **parent**, the first argument of `spawn`. Here a card holds a text
and a row, and the row holds two buttons:

<!-- guide-example: a-tree -->
```cpp
const flecs::entity card =
    plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{16}, .gap = 10},
                plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Window));
plum::makeLabel(card, "Delete all tasks?");

const flecs::entity buttons =
    plum::spawn(card, plum::LayoutContainer{.direction = plum::LayoutDirection::Row,
                                            .gap = 8});
plum::makeButton(buttons, "Delete", {.role = plum::ThemeColor::Danger});
plum::makeButton(buttons, "Cancel");
```

<img src="images/a-tree.png" width="960" alt="A card with the question Delete all tasks? and two buttons side by side">
<!-- /guide-example -->

Written as a tree:

```text
page
  card
    "Delete all tasks?"
    buttons
      "Delete"
      "Cancel"
```

`makeLabel` and `makeButton` are ordinary functions that call `spawn` for you and choose good
components. A button is no special kind of thing: it is an entity with a box, a color that changes
under the mouse, and a text as its child.

The card has a `LayoutContainer`, which places its children one below the other. In the row they go
side by side. Lesson 5 is about nothing else.

## What happens to a parent

What you do to a parent happens to everything in it. Move it, and its children move along. Delete it,
and they are gone. Here a click hides the card:

<!-- guide-example: hide-a-parent -->
```cpp
const flecs::entity toggle = plum::makeButton(page, "Show or hide the card");

const flecs::entity card =
    plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{16}, .gap = 10},
                plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Window));
plum::makeLabel(card, "I am a child of the card.");
plum::makeLabel(card, "So am I.");

toggle.observe<plum::Click>([card](plum::Click&) {
  if (card.has<plum::Hidden>()) {
    card.remove<plum::Hidden>();
  } else {
    card.add<plum::Hidden>();
  }
});
```

<img src="images/hide-a-parent.png" width="960" alt="A button, and below it a card with two lines of text">
<!-- /guide-example -->

`Hidden` is a component without any data, called a **tag**. An entity has it or it does not, so you
use `add` and `remove` instead of `set`. The two texts know nothing about it, and still they
disappear with the card.

## Try it

- Put a second card into the page, after the first.
- Put a card into the card.
- Let the button hide only one of the two texts.
- Replace the body of the click by `card.destruct();`, which deletes the card. What should happen on
  the second click? Use `card.is_alive()` to make it safe.

You now know the two ideas that everything else is built from: a tree of entities, and the components
on them. Next come the components you will use most: boxes, texts and colors.
