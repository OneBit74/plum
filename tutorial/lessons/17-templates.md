# Templates

**After this lesson** you can change how a thing looks in one place, and everything made from it
follows, also while the program runs.

## One description, many copies

A function such as `makeRow` runs, and then it is done. If you want all rows to have another color
later, you have to find them all. A **template** is a thing you build once and never see. What you see
are its **instances**: copies that remember what they were made from.

Press the button:

<!-- guide-example: a-template -->
```cpp
const flecs::entity tag = plum::makeTemplate(
    page.world(), "Tag", plum::LayoutContainer{.padding = {12, 5, 12, 5}},
    plum::surface(plum::ThemeColor::Raised, plum::ThemeRadius::Round));
plum::makeLabel(tag, "Tag").set<plum::Part>({"name"});

for (const char* text : {"home", "work", "garden"}) {
  const flecs::entity made = plum::instantiate(page, tag);
  const flecs::entity name = plum::part(made, "name");
  name.ensure<plum::TextVisual>().text = text;
  name.modified<plum::TextVisual>();
}

const flecs::entity paint = plum::makeButton(page, "Paint the template");
paint.observe<plum::Click>([tag](plum::Click&) {
  tag.ensure<plum::Themed>().box = plum::ThemeColor::Accent;
  plum::templateChanged(tag);
});
```

<img src="images/a-template.png" width="252" alt="Three tags made from one template, and a button that paints it">
<!-- /guide-example -->

- `makeTemplate` makes the template, with a name and components as for `spawn`. You put children into it
  as usual, with `spawn`, `makeLabel` or `makeButton`.
- `instantiate` copies all of it to a new place.
- `Part` gives a child a name. `part(made, "name")` finds that child in one instance.

The click changes the template, and `templateChanged` tells PLUM so. The instances follow with the next
frame.

> `ensure` gives you a component to write to, and `modified` says that you did. Here the text is
> new, and PLUM has to measure it again.

## What an instance keeps

The tags kept their texts when the template changed. An instance can have values of its own, and those
stay. In this example the second note got its own color before the template changes:

<!-- guide-example: own-value -->
```cpp
const flecs::entity note = plum::makeTemplate(
    page.world(), "Note", plum::LayoutContainer{.padding = glm::vec4{12}},
    plum::surface(plum::ThemeColor::Surface));
plum::makeLabel(note, "A note");

plum::instantiate(page, note);
const flecs::entity special = plum::instantiate(page, note);
special.ensure<plum::Themed>().box = plum::ThemeColor::Accent;
special.modified<plum::Themed>();

plum::makeButton(page, "Change the template").observe<plum::Click>([note](plum::Click&) {
  note.ensure<plum::Themed>().box = plum::ThemeColor::Danger;
  plum::templateChanged(note);
});
```

<img src="images/own-value.png" width="272" alt="Two notes from one template; the second has a color of its own">
<!-- /guide-example -->

Only the first note follows. PLUM compares the old value of the template with that of the instance. If
they are the same, the instance gets the new one. If not, somebody wanted it that way.

## The same, except

A **variant** is a template that is based on another one. It says only what is different:

<!-- guide-example: a-variant -->
```cpp
const flecs::entity plain = plum::makeTemplate(
    page.world(), "PlainLabel", plum::LayoutContainer{.padding = {12, 5, 12, 5}},
    plum::surface(plum::ThemeColor::Raised, plum::ThemeRadius::Round));
plum::makeLabel(plain, "Call Ada").set<plum::Part>({"name"});

const flecs::entity urgent = plum::makeVariant(page.world(), "UrgentLabel", plain);
urgent.ensure<plum::Themed>().box = plum::ThemeColor::Danger;

plum::instantiate(page, plain);
plum::instantiate(page, urgent);

const flecs::entity change = plum::makeButton(page, "Make the corners square");
change.observe<plum::Click>([plain](plum::Click&) {
  plain.ensure<plum::Themed>().radius = plum::ThemeRadius::Control;
  plum::templateChanged(plain);
});
```

<img src="images/a-variant.png" width="301" alt="A plain label and an urgent one, which is red">
<!-- /guide-example -->

The urgent label has a color of its own. Everything else comes from the plain one, so both get
new corners. With a copy of the code instead, you would have to remember to change both.

A variant can also add children and remove them. The [guide](../../docs/GUIDE.md) has the details under
"Variants".

## The row as a template

In the app, the row of a task becomes a template. Add this function to `todo.cpp`, below the `namespace`
without a name, and declare it in `todo.hpp`:

<!-- code: make-templates -->
```cpp
void makeTemplates(const flecs::world& world) {
  const flecs::entity row = plum::makeTemplate(world, "TaskRow", plum::rowLayout());
  plum::spawn(row, plum::Checkbox{}, plum::Part{"box"});
  const flecs::entity remove =
      plum::makeButton(row, "Remove", {.textSize = 13, .padding = {8, 3, 8, 3}});
  plum::compose(remove, plum::LayoutItem{.shrink = 0, .pushToEnd = true},
                plum::Part{"remove"});
}
```
<!-- /code -->

`compose` puts several components on an entity that exists already.

The template has everything that is the same for all rows. The title is not in it, nor what a click
does: that depends on the task. So `makeRow` stays, but no longer builds anything. Replace the lines that
make `row`, `box` and `remove`, and the one that gives `remove` its `LayoutItem`, by these:

<!-- code: row-parts -->
```cpp
const flecs::entity row =
    plum::instantiate(list, plum::findTemplate(list.world(), "TaskRow"));
const flecs::entity box = plum::part(row, "box");
const flecs::entity remove = plum::part(row, "remove");
```
<!-- /code -->

They have to stand at the start of the function, before the first use of `remove`. The bindings and
handlers stay as they are.

The template has to exist before the first row. In `main()`, call `todo::makeTemplates(world);` right
before `buildScene`. If you forget it, `findTemplate` finds nothing, and the program crashes in
`makeRow` as soon as there is a task.

Build it. The app looks as before. The difference is that the look of a row and its behavior now
stand in two places, joined by two names: `box` and `remove`. In lesson 19 this lets you change the one
without touching the other.

## Which one when

- A bundle: components for one entity.
- A function: several entities, built once, nobody will change their look later.
- A template: many of the same kind, or a look that you want to try out and change.

## Try it

- Add a second child to the tag, for example a small dot, when the button is pressed. Do the tags
  that exist already get it?
- What happens to the instances when you delete the template?

A template so far has no code. That is the subject of the [next lesson](18-behaviors.md).

## Answers

<details>
<summary>A new child</summary>

Yes. Instances follow in everything: values, components and children. In the handler, `spawn` the dot
into `tag` and call `templateChanged(tag)`.

</details>

<details>
<summary>Deleting the template</summary>

Nothing you can see. The instances stay, as ordinary entities. There is just nothing left to follow.

</details>
