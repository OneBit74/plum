# Images

**After this lesson** your app greets the user with a picture when there is nothing to do.

Start the app and remove all tasks. What is left is a large empty box. Is it empty, or is it broken? A
new user cannot tell. A picture and two words answer that.

## A file and a component

An image is a file. PLUM reads PNG and JPEG. Your project has one already, the icon. Copy it to where the
program looks for its files, the folder `assets`:

```sh
mkdir assets/images
cp icon/icon-256.png assets/images/plum.png
```

On the screen, an image is a component like `BoxVisual` and `TextVisual`:

<!-- guide-example: an-image -->
```cpp
plum::spawn(page, plum::ImageVisual{.path = "images/plum.png", .size = {96, 96}});
```

<img src="images/an-image.png" width="192" alt="A plum">
<!-- /guide-example -->

The path starts in the folder `assets`, as that of the font does.

## The size

This image has 256 pixels each way and is shown 96 wide and 96 high. PLUM stretches it to the size you
say, also to a wrong one:

<!-- guide-example: squashed -->
```cpp
plum::spawn(page, plum::ImageVisual{.path = "images/plum.png", .size = {160, 60}});
```

<img src="images/squashed.png" width="256" alt="The same plum, wide and flat">
<!-- /guide-example -->

So give an image a width and a height that fit its shape. Without `size`, it is as large as the file.

Two things can surprise you. A column with `LayoutAlign::Stretch` pulls an image wide, like everything
else in it. And a `LayoutItem` cannot make an image smaller than `size`: the layout takes care that
content is not cut off, and `size` counts as the content.

Why is a file of 256 pixels good for a size of 96? Remember lesson 4: on a screen with small, dense
pixels, PLUM uses more of them for the same size. Often it is two in each direction, so 96 become 192.
The file still has enough. One with 96 pixels would look blurry. As a rule, use an image with **at least
twice as many pixels** each way as the size you show it in.

> Do you have an image in two sizes, for example an icon drawn by hand for each? Name them `star.png` and
> `star@2x.png`, and write `star.png` in the code. PLUM takes the one that fits the screen.

## Loading

Reading a file and sending it to the GPU takes time, so it should happen only once per file. The
**image cache** does that. It is a service like the font cache, and your app does not have it yet. In
`getServices()`, add this beside the other lines with `.install`:

<!-- code: image-services -->
```cpp
.install(plum::getImageCacheComponent)
```
<!-- /code -->

Add `plum::IImageCache` to both lists of services, as you did with the store in lesson 13. In
`main()`, this goes below the line with `registerFontAssets`:

<!-- code: image-main -->
```cpp
plum::registerImageAssets(world, *services.get<plum::IImageCache*>());
```
<!-- /code -->

From now on, every `ImageVisual` finds its image there. Ten rows with the same picture load it once.

## An empty list

In `buildTodo`, add this below `list`, above `bindEach`:

<!-- code: empty-list -->
```cpp
const flecs::entity empty = plum::spawn(
    list, plum::LayoutContainer{.padding = glm::vec4{20}, .gap = 10,
                                .align = plum::LayoutAlign::Center});
plum::spawn(empty, plum::ImageVisual{.path = "images/plum.png", .size = {96, 96}});
plum::makeLabel(empty, "No tasks yet", 0, plum::ThemeColor::TextDim);
plum::bindShown(empty, [tasks] { return tasks.get().empty(); });
```
<!-- /code -->

There is nothing new in it but the image. `bindShown` lets it appear when the last task goes, and
disappear with the first new one.

Build it, start it and remove all tasks. You see the plum at the top of the box, and below it "No tasks yet".

## When it does not show

If PLUM cannot read a file, it shows this in its place:

<!-- guide-example: missing-image -->
```cpp
plum::spawn(page, plum::ImageVisual{.path = "images/plumm.png", .size = {96, 96}});
```

<img src="images/missing-image.png" width="192" alt="A checkerboard in magenta and black">
<!-- /guide-example -->

It is ugly on purpose, so that you notice it before your users do. The terminal says which file it
was. Usually it is a typing error or the wrong folder. On Linux, `Plum.png` and `plum.png` are also two
different files.

If you see nothing at all, not even this, look into the terminal again. "no image cache registered" means
that the line with `registerImageAssets` is missing in `main()`.

## Try it

- Make the plum pale, so that it does not draw so much attention. `ImageVisual` has a member `tint`, a
  color that the image is multiplied with.
- Make a picture that can be pressed like a button. What does somebody get who cannot see it?

You have written `LayoutContainer`, `LayoutItem` and a surface next to each other many times now. The
[next lesson](16-building-blocks.md) gives such groups a name.

## Answers

<details>
<summary>A pale plum</summary>

<!-- guide-example: pale-image -->
```cpp
plum::spawn(page, plum::ImageVisual{.path = "images/plum.png", .size = {96, 96},
                                    .tint = {1, 1, 1, 0.3F}});
```

<img src="images/pale-image.png" width="192" alt="A pale plum">
<!-- /guide-example -->

The last number of a color says how opaque it is. Three times 1 leaves the colors as they are, and 0.3
lets most of the background through.

</details>

<details>
<summary>A picture as a button</summary>

<!-- guide-example: image-button -->
```cpp
const flecs::entity picture = plum::spawn(
    page, plum::ImageVisual{.path = "images/plum.png", .size = {64, 64}},
    plum::Interactive{}, plum::Focusable{}, plum::Accessible{.name = "Eat a plum"});

const plum::State<int> eaten{0};
picture.observe<plum::Click>([eaten](plum::Click&) { eaten.set(eaten.get() + 1); });
plum::bindText(plum::makeLabel(page, ""), [eaten] {
  return "Eaten: " + std::to_string(eaten.get());
});
```

<img src="images/image-button.png" width="160" alt="A plum that can be pressed, and how often it was">
<!-- /guide-example -->

`Interactive` makes it react to the mouse, and `Focusable` lets the Tab key reach it. A picture has no
text, so a screen reader, which reads the screen aloud, would have nothing to say. `Accessible` gives it
a name. There is more about this in [lesson 21](21-for-everyone.md).

The plum in the empty list needs no name. It is only decoration, and the words below it say everything.

</details>
