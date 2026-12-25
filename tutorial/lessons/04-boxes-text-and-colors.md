# Boxes, text and colors

Almost everything you see in a window is a box or a text. This lesson shows what they can look like.

**After this lesson** you can draw a card for a task of the to-do list, in colors that fit together.

## Text

`makeLabel` takes three things after the parent: the text, its size, and its color. Leave the last
two out and you get normal text.

<!-- guide-example: text-sizes -->
```cpp
plum::makeLabel(page, "My tasks", 28.0F);
plum::makeLabel(page, "Water the plants");
plum::makeLabel(page, "Every Monday", 13.0F, plum::ThemeColor::TextDim);
```

<img src="images/text-sizes.png" width="215" alt="A large title, a line of normal size and a small gray one">
<!-- /guide-example -->

The size is in **pixels**, and so is every length in PLUM. On a screen with small, dense pixels, PLUM
uses several of them for one of yours. Your window has the right size everywhere, and text stays
sharp.

A label is one line long, however long that is. For text that continues on the next line, `spawn` it
yourself and set `.wrap`:

<!-- guide-example: long-text -->
```cpp
plum::spawn(
    page,
    plum::TextVisual{.text = "This text is too long for one line, so it continues below.",
                     .size = 15, .wrap = true},
    plum::Themed{.text = plum::ThemeColor::Text},
    plum::LayoutItem{.width = plum::SizeRule::fixed(200)});
```

<img src="images/long-text.png" width="296" alt="A sentence broken into several lines">
<!-- /guide-example -->

`TextVisual` is the component that draws text, as `BoxVisual` draws a box. `makeLabel` uses it too.
If your text does not wrap, check that the entity has a width: without one it takes all it needs.

## Boxes

You met `BoxVisual` in the last lesson. Here it is again, in three variations:

<!-- guide-example: box-looks -->
```cpp
const plum::LayoutItem size{plum::SizeRule::fixed(120), plum::SizeRule::fixed(40)};
const glm::vec4 violet{0.55F, 0.36F, 0.96F, 1.0F};
const glm::vec4 halfViolet{0.55F, 0.36F, 0.96F, 0.5F};

plum::spawn(page, size, plum::BoxVisual{.color = violet});
plum::spawn(page, size,
            plum::BoxVisual{.color = halfViolet, .cornerRadii = glm::vec4{12}});
plum::spawn(page, size, plum::BorderVisual{.width = 2, .color = violet});
```

<img src="images/box-looks.png" width="216" alt="Three boxes: a violet one, a half transparent one with round corners, and an outline">
<!-- /guide-example -->

- The second color has 0.5 as its last number, the **opacity**. 1 hides what is behind the box, 0
  makes the box invisible, and with 0.5 the two mix.
- `cornerRadii` has four numbers, one for each corner. `glm::vec4{12}` uses 12 for all of them. `glm`
  is a small library for vectors and matrices.
- The third entity has no `BoxVisual` at all, only the outline.

## Colors with a name

You could pick numbers for every color. After twenty boxes, five of them would have almost the same
gray, and changing "the gray" would mean finding them all.

PLUM has a **theme** instead: a list of colors, each with a name for what it is used for. You say
what a thing is, and the theme says which color that means.

<!-- guide-example: task-card -->
```cpp
const flecs::entity card =
    plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{12}, .gap = 4},
                plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Control));
plum::makeLabel(card, "Water the plants");
plum::makeLabel(card, "Every Monday", 13.0F, plum::ThemeColor::TextDim);
```

<img src="images/task-card.png" width="236" alt="A card with the text Water the plants and a gray line below it">
<!-- /guide-example -->

`surface` makes a box in a theme color, here `ThemeColor::Surface`, the color for areas inside a
window. `ThemeRadius::Control` rounds its corners the way the theme rounds buttons. These are the
names you need most:

- `Window`: the page behind everything
- `Surface`: an area on the page, such as a card or a list
- `Raised`: a button
- `Text` and `TextDim`: normal and less important text
- `Accent`: the one thing that should catch the eye
- `Danger`: something that deletes, or an error

Use numbers for what has a color of its own, such as a flag or a chart, and names for everything
else. In lesson 10 you change the whole theme at once.

> The card has no size. It has a `LayoutContainer`, and such an entity is as large as its children
> need. The next lesson is about that.

## Try it

- Make a small tag with the word "new" in the accent color, with fully round ends.
- Give the task card a red outline, for a task that is due today. Use a name for the red.
- Change the opacity of the card's color. What do you see through it?

[Next](05-layout.md): how things find their place.

## Answers

<details>
<summary>The tag</summary>

The tag is a card with little padding. `ThemeRadius::Round` makes the ends round, and `TextOnAccent`
is the text color that can be read on the accent color:

<!-- guide-example: pill -->
```cpp
const flecs::entity tag =
    plum::spawn(page, plum::LayoutContainer{.padding = {10, 3, 10, 3}},
                plum::surface(plum::ThemeColor::Accent, plum::ThemeRadius::Round));
plum::makeLabel(tag, "new", 13.0F, plum::ThemeColor::TextOnAccent);
```

<img src="images/pill.png" width="142" alt="A small round tag in the accent color with the text new">
<!-- /guide-example -->

</details>

<details>
<summary>The red outline</summary>

`surface` is short for two components, `BoxVisual` and `Themed`. `Themed` holds the names. To name the
color of the outline as well, write it out:

<!-- guide-example: marked-card -->
```cpp
const flecs::entity card =
    plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{12}, .gap = 4},
                plum::BoxVisual{},
                plum::BorderVisual{.width = 2},
                plum::Themed{.box = plum::ThemeColor::Surface,
                             .border = plum::ThemeColor::Danger,
                             .radius = plum::ThemeRadius::Control});
plum::makeLabel(card, "Pay the rent");
plum::makeLabel(card, "Due today", 13.0F, plum::ThemeColor::TextDim);
```

<img src="images/marked-card.png" width="206" alt="The task card with a red outline">
<!-- /guide-example -->

</details>

<details>
<summary>The opacity</summary>

This is a trick question: a named color comes from the theme, and `Themed` replaces the one in
`BoxVisual`. With a color in numbers, you see the page through the card.

</details>
