# Layout

In the last lesson you never said where a thing goes, only what it goes into. PLUM found the places.
This is called **layout**.

**After this lesson** you can build the frame of the to-do app, and it fits a window of any size.

## Why not just coordinates?

You could put every button at a fixed x and y. Then a text gets longer, the user makes the window
smaller, and buttons lie on top of each other. So you describe rules instead, such as "side by side,
8 pixels apart", and PLUM computes the coordinates again whenever something changes.

## Columns and rows

An entity with a `LayoutContainer` arranges its children one after the other: below each other in a
**column**, or side by side in a **row**. A column is the default.

<!-- guide-example: row-and-column -->
```cpp
plum::makeLabel(page, "The page is a column.");
plum::makeLabel(page, "This row is one of its items:");

const flecs::entity row = plum::spawn(
    page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8});
plum::makeButton(row, "One");
plum::makeButton(row, "Two");
plum::makeButton(row, "Three");
```

<img src="images/row-and-column.png" width="297" alt="Two texts above a row with three buttons">
<!-- /guide-example -->

That is most of it. Every window you will build is rows in columns in rows.

## Space around and between

`padding` is the space between the container's edge and its children. `gap` is the space between one
child and the next.

<!-- guide-example: padding-and-gap -->
```cpp
const flecs::entity card =
    plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{24}, .gap = 12},
                plum::surface(plum::ThemeColor::Surface));
plum::makeLabel(card, "24 pixels to every edge,");
plum::makeLabel(card, "12 pixels to the next text.");
```

<img src="images/padding-and-gap.png" width="320" alt="Two texts in a box, with space around and between them">
<!-- /guide-example -->

`padding` has four numbers: left, top, right, bottom. `glm::vec4{24}` uses the same for all.

## How large is a thing?

`LayoutItem` answers this, once for the width and once for the height. There are three rules you need
all the time:

- `SizeRule::fit()`: as large as the content needs. This is the default.
- `SizeRule::fixed(64)`: 64 pixels.
- `SizeRule::grow()`: all the space that is left over.

`grow` is the one that makes a window adapt. Here the gray area takes what the button does not need.
The page has a frame in this example. Drag its lower right corner to see it:

<!-- guide-example: grow -->
```cpp
const flecs::entity row = plum::spawn(
    page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8});
plum::spawn(row, plum::LayoutItem{.width = plum::SizeRule::grow(),
                                  .height = plum::SizeRule::fixed(30)},
            plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Control));
plum::makeButton(row, "Add", {.role = plum::ThemeColor::Accent});
```

<img src="images/grow.png" width="396" alt="A gray area that fills the row, and a button at its end">
<!-- /guide-example -->

If something that should grow stays small, look at its parent. A child can only fill space that its
parent has, and a parent that is `fit` is just as large as its children.

## Aligning

A column decides where its children go from top to bottom. `align` decides the other direction:

- `Start`: at the left edge. This is the default.
- `Center` and `End`: in the middle and at the right edge.
- `Stretch`: as wide as the column.

In a row it is the same, turned: `Center` puts a text and a taller button on one line. You will want
that in almost every row, so PLUM has a function for it: `plum::rowLayout()` returns a `LayoutContainer` for
a row with `Center` and a gap of 8. Another gap goes into the parentheses, as in `plum::rowLayout(12)`.

## The frame of the to-do app

Three things below each other: a row to type in, the list, and a row with the count. The list grows
in both directions, so it gets all the height that the two rows leave. Drag the corner again:

<!-- guide-example: app-frame -->
```cpp
const flecs::entity top = plum::spawn(page, plum::rowLayout());
plum::spawn(top, plum::LayoutItem{.width = plum::SizeRule::grow(),
                                  .height = plum::SizeRule::fixed(30)},
            plum::surface(plum::ThemeColor::Field, plum::ThemeRadius::Control));
plum::makeButton(top, "Add", {.role = plum::ThemeColor::Accent});

plum::spawn(page, plum::LayoutItem{.width = plum::SizeRule::grow(),
                                   .height = plum::SizeRule::grow()},
            plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Control));

const flecs::entity bottom = plum::spawn(page, plum::rowLayout());
plum::makeLabel(bottom, "3 tasks left", 0, plum::ThemeColor::TextDim);
plum::makeButton(bottom, "Remove done").set<plum::LayoutItem>({.pushToEnd = true});
```

<img src="images/app-frame.png" width="396" alt="The frame of the to-do app: an input row, a large list area and a row with a button at its end">
<!-- /guide-example -->

`pushToEnd` moves an item to the end of its row, and all the free space goes before it.

> The page in this example has `.align = plum::LayoutAlign::Stretch`, so that the two rows are as
> wide as the page. Set it for your page too, in `main()`.

The gray areas are stand-ins. In lesson 8 the first becomes a text field, and in lesson 9 the second
becomes a list.

## Try it

- Put two boxes into a row, the left one always twice as wide as the right one. `grow` takes a
  number.
- Put a text exactly into the middle of a large box. There is a second setting beside `align`.
- Add a second button to the lower row of the app, after "Remove done". Where does it go, and why?

[Next](06-clicks-and-events.md) the buttons begin to do something.

## Answers

<details>
<summary>Twice as wide</summary>

The number is the share of the free space, here two parts to one:

<!-- guide-example: two-to-one -->
```cpp
const flecs::entity row = plum::spawn(
    page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8});
plum::spawn(row, plum::LayoutItem{.width = plum::SizeRule::grow(2),
                                  .height = plum::SizeRule::fixed(40)},
            plum::surface(plum::ThemeColor::Accent));
plum::spawn(row, plum::LayoutItem{.width = plum::SizeRule::grow(1),
                                  .height = plum::SizeRule::fixed(40)},
            plum::surface(plum::ThemeColor::Danger));
```

<img src="images/two-to-one.png" width="396" alt="Two boxes in a row, the left one twice as wide">
<!-- /guide-example -->

</details>

<details>
<summary>Exactly in the middle</summary>

`align` works across the direction of the container, and `justify` along it:

<!-- guide-example: in-the-middle -->
```cpp
const flecs::entity box =
    plum::spawn(page, plum::LayoutContainer{.align = plum::LayoutAlign::Center,
                                            .justify = plum::LayoutJustify::Center},
                plum::LayoutItem{plum::SizeRule::fixed(240), plum::SizeRule::fixed(100)},
                plum::surface(plum::ThemeColor::Surface));
plum::makeLabel(box, "Nothing to do");
```

<img src="images/in-the-middle.png" width="336" alt="A text in the middle of a large box">
<!-- /guide-example -->

</details>

<details>
<summary>A second button</summary>

It goes to the end as well. The free space goes before "Remove done", and what comes
after it simply follows.

</details>
