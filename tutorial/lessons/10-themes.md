# Themes

In lesson 4 you gave colors names instead of numbers. Here is the reward.

**After this lesson** your program has a light and a dark look, and you can add your own.

## Switching

PLUM brings two themes, "Dark" and "Light". One line switches the whole window. Try it, it works on
this tutorial too:

<!-- guide-example: switch-theme -->
```cpp
const flecs::entity row = plum::spawn(
    page, plum::LayoutContainer{.direction = plum::LayoutDirection::Row, .gap = 8});
plum::makeButton(row, "Light").observe<plum::Click>([](flecs::entity self, plum::Click&) {
  plum::useTheme(self.world(), "Light");
});
plum::makeButton(row, "Dark").observe<plum::Click>([](flecs::entity self, plum::Click&) {
  plum::useTheme(self.world(), "Dark");
});
```

<img src="images/switch-theme.png" width="229" alt="Two buttons, Light and Dark">
<!-- /guide-example -->

Every color with a name is looked up when it is drawn, so everything changes with the next frame. The
theme belongs to the `world`, and so there is one for all that is in it. The tutorial and its examples
share a world, and that is why they change together. When you go to another lesson, the tutorial
goes back to its own theme.

If a part of your window keeps its old color, it has a color in numbers. Give it a name.

## Your own theme

Start with one of the two and change what you like:

<!-- guide-example: own-theme -->
```cpp
plum::Theme forest = plum::Theme::dark();
forest.set(plum::ThemeColor::Window, {0.09F, 0.14F, 0.11F, 1.0F});
forest.set(plum::ThemeColor::Surface, {0.12F, 0.19F, 0.15F, 1.0F});
forest.set(plum::ThemeColor::Accent, {0.20F, 0.55F, 0.33F, 1.0F});
plum::setTheme(page.world(), "Forest", forest);

const flecs::entity button =
    plum::makeButton(page, "Into the forest", {.role = plum::ThemeColor::Accent});
button.observe<plum::Click>([](flecs::entity self, plum::Click&) {
  plum::useTheme(self.world(), "Forest");
});
```

<img src="images/own-theme.png" width="223" alt="A button that switches to a theme called Forest">
<!-- /guide-example -->

`setTheme` adds it under a name, and `useTheme` shows it.

Change few colors and look at the result often. A theme has pairs that must be easy to tell apart:
`Text` on `Window`, `Text` on `Surface`, and `TextOnAccent` on `Accent`. Gray text on gray is the
mistake that is made most often. If you have to look twice, others cannot read it.

## More than colors

A theme also has the radius of corners and the size of text. `controlRadius` is for buttons and
fields, `windowRadius` for windows and cards. They apply at once, like colors. A new **text size**
only applies to labels and controls you make afterwards, so choose sizes before you build the scene.

## Try it

- Make a theme from the light one, with very round buttons and an accent color you like.
- Put a switch into your program that chooses between light and dark. You need a `ToggleSwitch` from
  lesson 7, its event `Toggled`, and `useTheme`.

You have met everything the to-do app needs. [Next](11-the-finished-app.md) we put it together.

## Answers

<details>
<summary>A round theme</summary>

<!-- guide-example: round-theme -->
```cpp
plum::Theme round = plum::Theme::light();
round.controlRadius = 14;
round.set(plum::ThemeColor::Accent, {0.70F, 0.20F, 0.45F, 1.0F});
plum::setTheme(page.world(), "Round", round);

const flecs::entity button =
    plum::makeButton(page, "Make it round", {.role = plum::ThemeColor::Accent});
button.observe<plum::Click>([](flecs::entity self, plum::Click&) {
  plum::useTheme(self.world(), "Round");
});
```

<img src="images/round-theme.png" width="221" alt="A button that switches to a theme with round controls">
<!-- /guide-example -->

</details>

<details>
<summary>The switch</summary>

Observe `Toggled` on it. The event's member `on` says which theme to use:
`plum::useTheme(self.world(), toggled.on ? "Light" : "Dark");`

</details>
