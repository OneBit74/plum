# Styled text: ranges with their own color, font and underline

For the tutorial (roadmap 6.1): a paragraph with `code`, emphasis and links in it, and colored
code. Today a `TextVisual` has one font and one color; several texts in a wrapping row do not
wrap as a paragraph, since each breaks inside its own box.

## What a program writes

```cpp
struct TextSpan {
  std::uint32_t begin{};               // bytes of TextVisual::text, [begin, end)
  std::uint32_t end{};
  std::optional<glm::vec4> color{};    // unset: the text's
  std::optional<ThemeColor> role{};    // a theme color instead
  std::string fontPath{};              // empty: the text's font
  bool underline{false};
};
// TextVisual gets: std::vector<TextSpan> spans{};
```

- Later spans win where they overlap, each only in what it sets. Ends past the text, or inside a
  character, are moved to the nearest character before; wrong ones never throw.
- One size per text. Headings are texts of their own, and a line keeps one height.
- Spans are plain data: reflected, in template files, copied. Markup is the program's business
  (the tutorial's Markdown makes spans); the engine has no markup language.
- Changing `text` does not move spans: whoever sets one sets both.

## Shaping, breaking, drawing

- **Color and underline do not split shaping.** Kerning and ligatures stay as they are, and
  changing a color costs no shaping and no layout. `Text` (the renderer's) gets color ranges;
  `drawText` picks a glyph's color by its cluster, as vertices have a color each already. A
  ligature takes the color of its first character.
- **Fonts split a line into segments**, each shaped by its own font with the cache there is.
- **Breaks come from the whole line**, not from the segments: between `code` and the comma after
  it no line may end. The segments' pieces are joined where the line's text allows no break.
- **Line height** is that of the highest font used in the text, the same for all its lines; all
  segments stand on one baseline.
- **Underlines** are boxes along `ShapedRun::spans()`, so they follow right-to-left runs. They
  are one physical pixel or more thick and break with the line.
- **Without spans nothing changes**: the present path stays, byte for byte in its cost.

One function lays a styled paragraph out (lines, segments, their x), and measuring, drawing and
finding what is under the pointer all use it, so they cannot disagree.

`std::optional<std::size_t> textOffsetAt(flecs::entity, glm::vec2 point)`: the character under a
window point, through the inverse of the entity's world transform. Links are built on it.

## Limits

- Segments of different fonts are ordered by the paragraph's direction. Bidi inside one segment
  is right; a right-to-left phrase that spans two fonts is not reordered as a whole.
- Bold and italic are fonts by path; none are made from the regular one.

## Steps

1. Color ranges and underlines (renderer, `TextVisual`), which colored code needs.
2. Fonts by range: segments, breaks across them, layout.
3. `textOffsetAt`, then links (roadmap 6.1, next point).

Each with unit tests; 1 also with a GPU test, 2 with wrapped, right-to-left and turned cases.
The guide's `TextVisual` section, a recipe and the Gallery's Text page show them.
