# Clicks and events

So far the window only shows things. Now it answers.

**After this lesson** you can react to clicks on anything, and remove a task from the screen without a
crash.

## Hearing a click

`observe` registers a function for an event on one entity. PLUM calls it each time the event happens
there. Click the box, and click it again:

<!-- guide-example: click-a-box -->
```cpp
const flecs::entity box =
    plum::spawn(page,
                plum::LayoutItem{plum::SizeRule::fixed(160), plum::SizeRule::fixed(64)},
                plum::BoxVisual{.color = {0.55F, 0.36F, 0.96F, 1.0F}},
                plum::Interactive{});

box.observe<plum::Click>([](flecs::entity self, plum::Click&) {
  if (self.has<plum::BorderVisual>()) {
    self.remove<plum::BorderVisual>();
  } else {
    self.set<plum::BorderVisual>({.width = 4, .color = {1.0F, 0.8F, 0.3F, 1.0F}});
  }
});
```

<img src="images/click-a-box.png" width="256" alt="A violet box to click">
<!-- /guide-example -->

Three things to see here:

- `Interactive` makes an entity take part in clicking. It is a tag, like `Hidden`. Without it the
  mouse goes through the box, and nothing happens. A button from `makeButton` has it already.
- `<plum::Click>` names the event. The function gets the event itself, with details such as the
  position of the mouse.
- `self` is the entity that was clicked. You can leave this parameter out when you do not need it.

If a click does nothing, check for `Interactive` first.

## Changing something else

Often a click on one thing changes another. The function needs that other entity, so you capture it:

<!-- guide-example: hide-a-hint -->
```cpp
const flecs::entity hint = plum::makeLabel(page, "Tick a task when it is done.");
const flecs::entity button = plum::makeButton(page, "Got it");

button.observe<plum::Click>([hint](plum::Click&) { hint.add<plum::Hidden>(); });
```

<img src="images/hide-a-hint.png" width="289" alt="A hint and a button that hides it">
<!-- /guide-example -->

Capture entities by value, as `[hint]`. The function runs long after `buildScene` has returned, when
its local variables are gone. A reference to one of them, `[&hint]`, would point to nothing. The
compiler does not warn you about this.

## Removing what was clicked

A Remove button deletes the row it is in. That row contains the button, whose click is being handled
right now. Deleting it in the middle of its own event pulls the ground from under PLUM's feet, and
the program crashes. So ask PLUM to do it a moment later:

<!-- guide-example: remove-a-row -->
```cpp
const flecs::entity row = plum::spawn(
    page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8,
                                .align = plum::LayoutAlign::Center});
plum::makeLabel(row, "Water the plants");
const flecs::entity remove = plum::makeButton(row, "Remove");

remove.observe<plum::Click>([row](plum::Click&) {
  plum::afterEvents(row.world(), [row] {
    if (row.is_alive()) {
      row.destruct();
    }
  });
});
```

<img src="images/remove-a-row.png" width="305" alt="A task with a Remove button">
<!-- /guide-example -->

`afterEvents` keeps your function and runs it when all events of this frame are done. You need it in
a handler for two things:

- **deleting** the clicked entity or anything around it;
- **making** entities with handlers of their own, such as a new row with a button.

Changing components, and adding or removing tags such as `Hidden`, is fine right away. From lesson 9
on you rarely need `afterEvents`, because lists do this for you.

## An event goes up

A click on a button is also a click on the card around it. The event goes first to the button, then
to its parent, then to that one's parent, up to the root. This is called **bubbling**. It lets one
handler serve many children.

<!-- guide-example: bubbling -->
```cpp
const flecs::entity card =
    plum::spawn(page, plum::LayoutContainer{.padding = glm::vec4{16}, .gap = 10},
                plum::surface(plum::ThemeColor::Surface, plum::ThemeRadius::Window),
                plum::Interactive{});
plum::makeButton(card, "The card hears me");
const flecs::entity quiet = plum::makeButton(card, "The card does not hear me");

card.observe<plum::Click>([](flecs::entity self, plum::Click&) {
  if (self.has<plum::BorderVisual>()) {
    self.remove<plum::BorderVisual>();
  } else {
    self.set<plum::BorderVisual>({.width = 3, .color = {1.0F, 0.8F, 0.3F, 1.0F}});
  }
});
quiet.observe<plum::Click>([](plum::Click& click) { click.handled = true; });
```

<img src="images/bubbling.png" width="348" alt="A card with two buttons">
<!-- /guide-example -->

The second button sets `handled`, and the event stops there. Do this when a button sits on something
that can be clicked too, and one click should not do both.

## Try it

- Let the button for the hint show it again on the second click.
- Make three green boxes that each turn red when clicked. Write the handler only once.
- In the last example, click the card beside the buttons. Why does that work, and what would happen
  without `Interactive` on the card?

Our handlers ask an entity what it looks like to find out what to do: does it have a border? With
more than one thing on the screen this gets confusing. The [next lesson](07-state-and-bindings.md)
has something better.

## Answers

<details>
<summary>Showing the hint again</summary>

The hint is there as long as it does not have `Hidden`:

<!-- guide-example: show-again -->
```cpp
const flecs::entity hint = plum::makeLabel(page, "Tick a task when it is done.");
const flecs::entity button = plum::makeButton(page, "Show or hide the hint");

button.observe<plum::Click>([hint](plum::Click&) {
  if (hint.has<plum::Hidden>()) {
    hint.remove<plum::Hidden>();
  } else {
    hint.add<plum::Hidden>();
  }
});
```

<img src="images/show-again.png" width="289" alt="A hint and one button that hides and shows it">
<!-- /guide-example -->

</details>

<details>
<summary>One handler for three boxes</summary>

With `self`, one function works for every box, because it changes whichever was clicked:

<!-- guide-example: one-handler -->
```cpp
const flecs::entity row = plum::spawn(
    page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8});
const auto handler = [](flecs::entity self, plum::Click&) {
  self.set<plum::BoxVisual>({.color = {0.9F, 0.3F, 0.4F, 1.0F}});
};
for (int i = 0; i < 3; ++i) {
  plum::spawn(row, plum::LayoutItem{plum::SizeRule::fixed(60), plum::SizeRule::fixed(40)},
              plum::BoxVisual{.color = {0.3F, 0.7F, 0.5F, 1.0F}}, plum::Interactive{})
      .observe<plum::Click>(handler);
}
```

<img src="images/one-handler.png" width="292" alt="Three colored boxes in a row">
<!-- /guide-example -->

</details>

<details>
<summary>Clicking the card</summary>

The card has `Interactive`, so it can be clicked itself. Without it, a click beside the buttons would
do nothing. A click on the first button would still reach the card: the event starts at the button,
and going up does not need `Interactive`.

</details>
