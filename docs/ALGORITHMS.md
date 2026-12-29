# Algorithms and data structures

How the engine works inside: the data structures and algorithms of each part, with the
files they live in. `docs/GUIDE.md` explains how to use the engine; this file explains how
it is built. Keep it current: a change to a data structure or algorithm updates this file
in the same commit (see `CLAUDE.md`).

## ECS and scene

`plum/ecs/src/scene.cpp`, `interaction.cpp`, `stacking.hpp`, `modal.cpp`

- **flecs archetype storage.** Entities with the same set of components share a table, one
  array per component. Queries iterate tables, not entities; cached queries remember their
  matching tables (the layout cache uses one with optional terms).
- **Hierarchy.** Parent links are `(ChildOf, parent)` pairs; `OrderedChildren` (added to every
  entity with a `Transform2D`) keeps siblings in creation order, which is drawing and layout
  order. `placeBefore`/`placeAfter` reorder with `ecs_set_child_order`.
- **Scene pass.** One depth-first traversal from the root (`updateWorldTransforms`,
  `submitDrawables`): world transform = parent × local (`glm::mat3` affine); draw order key
  (layer, stack, z), then the material (boxes, shaders of programs and strokes 0, fonts, path fills, image
  textures: so equal z draws by kind), ties broken by scene order through the renderer's
  stable sort. A
  stacking context (window) replaces its descendants' layer with the outermost context's and
  gives them its stack rank (`detail::StackScope`), so a window draws as one unit.
  `drawSubtree` (tools: the Inspector's render view) runs the same traversal from one
  entity with a view matrix multiplied in front of every world transform, a starting clip
  rectangle, and one (layer, stack) for everything, so the copy sorts as a unit wherever it
  is put. A walk before it collects the (layer, stack, z) the scene draws the subtree with
  (from the scope of the stacking context around it), sorted without duplicates; an
  entity's z is the view's z plus its place in that list (steps of 1, smaller when more
  than `kSubtreeDepth` do not fit), found by binary search: O(n log n) per drawn subtree; `drawnBounds` is the matching union of
  `visualArea`s through world transforms, stopping at clipping containers (their clip
  rectangle stands for their content).
- **Stack ranks** (`detail::StackRanks`, a world singleton). Contexts form a tree (parent =
  nearest context above; a `Modal` is always a root). The tree is flattened in pre-order,
  siblings sorted by (`order`, entity id), into ranks 1, 2, 3...: a nested context comes
  right after its parent (in front of the parent's own content) and before the parent's
  next sibling, so each subtree stays contiguous. Rebuilt lazily (O(n log n) over the
  contexts, n small) when a dirty flag is set by observers: `StackingContext` set/removed,
  `Modal` added/removed, any `(ChildOf, *)` added/removed, and by raising. Raising
  (`raiseAmongSiblings`) gives a context the highest order among its siblings (renumbering
  the siblings 0, 1, 2... when orders run out); a press raises each context around it.
- **Picking** (`pick`, `pickTopmost`, `pickDropTarget`, `pickFileDropTarget`) repeats the same traversal; each hit
  is a candidate compared by (layer, stack, z, sequence number), the last drawn wins. Points
  are tested in the entity's local space (inverse world transform), so rotated and scaled
  boxes hit where drawn; rounded corners use the box's signed distance; an entity without a
  rectangle is tested by the block of its text's lines (first by its height, which takes no shaping)
  and by its path ("Hits on paths"). A stacking
  context's own area blocks what lies behind it. An active modal sets a floor
  (layer, stack) below which nothing is hit. A file drop that hits a covering context or
  nothing goes to the nearest `FileDropTarget` among the ancestors of that context (or the
  root), up to the modal.
- **Pointer shape** (`pointerShapeOf`): from the held entity, else the hovered one, up to the
  nearest `PointerCursor` or the stacking context. A resize shape's direction goes through the
  entity's world matrix and is rounded to the nearest of the four there are (45° apart).
- **Event bubbling** (`bubble`): emits on the entity, then each ancestor (time proportional
  to the entity's depth), until a handler sets `handled` or the modal is reached.

## Layout

`plum/ecs/src/layout.cpp`, `layout_cache.cpp`

- **Flexbox-like, two passes.** *Measure* bottom-up computes preferred, minimum and maximum
  sizes per entity (`LayoutNode`s in a hash map keyed by entity id, `layout_store.hpp`);
  *arrange* top-down writes positions (snapped to physical pixels) and `LayoutRect`s.
- **Flexible lengths** follow the CSS algorithm: distribute the free space by grow weight
  (or shrink × basis), freeze items that hit their minimum or maximum, redistribute among
  the rest until nothing moves. Across the direction, stretch is clamped to min/max and
  oversized items are narrowed to the container. `shrink` 0 raises the minimum along the
  direction only (`MeasuredSizes::minimumAlong`; the container picks, so a child's measured
  sizes hold when the direction changes).
- **Lines** (`LayoutContainer::wrap`): arrange breaks the items greedily by their basis
  sizes (an item starts a new line when it plus the gap would pass the inner size; every
  line takes at least one), then runs flexible lengths, justify and pushed items per line;
  a line is as large across as its largest item (narrowed to the container), and lines
  stack `gap` apart. Without `wrap` it is one line as large as the container.
- **Wrapping text and wrapping containers** need a second measure: their height depends on
  the width they get. After the first measure a *trial arrange* finds the widths
  (`trialWidth` for text; `trialMain`, the inner size along, for containers, where the
  second measure breaks lines the same way to get the height). It writes no components and
  only visits subtrees in which something wraps (`LayoutNode::wraps`); the second measure
  and one arrange follow. In the first measure a wrapping container measures
  as one line, with its widest item's minimum as its own.
- **Percentages** resolve in arrange against the parent's inner size (the root: against
  the available size), clamped to the item's min/max; in measure they count as fit.
- **Grids** (`LayoutContainer::columns`): measure takes per column the widest cell and its
  widest minimum (fixed columns: their value), per row the tallest cell; arrange resolves
  column widths (basis by rule; leftover to grow columns by weight; missing room taken
  from non-fixed columns in proportion to their width, freezing at their minimum, like
  flexible lengths), then places each cell's item by `justify` horizontally and
  `align`/`alignSelf` vertically within its row.
- **Pushed items** (`pushToEnd`): a line's leftover space is split equally before each
  pushed item; justify only spends space when nothing is pushed.
- **Layout reuse** (`updateLayoutIfChanged`): per root a `LayoutCache{dirty, available,
  contentScale}`. Each laid-out entity keeps `LayoutInputs`, a copy of the values layout read
  (sizing rules, text, size, font, features, wrap, image and path size, scroll settings and offset,
  a scroll container's draw order, text field parameters). `detectLayoutChanges` compares copies and components through one cached
  query each frame (time proportional to the number of nodes, no text measuring), updates
  a differing copy and marks its root. Observers on OnAdd/OnRemove of `(ChildOf, *)`,
  `Hidden`, `Floating`, `BeingDragged` and the layout components catch structure changes.
  `markLayoutDirty` walks up to the root (stops at `Floating`) and sets `dirty`, data only.
- **Partial layout** (`LayoutStore`, one per world, `KeptLayouts`): the nodes live on
  between layouts. `markLayoutDirty` invalidates the nodes from the entity up to its root.
  Measure returns the kept sizes of a valid node without descending; arrange skips a node
  that was arranged since it was measured and gets the same size, so the work is the way to
  the change (each container there looks at all its items once) plus what gets another size.
  Both measures are kept (`measured[2]`): the first knows no widths, the second depends only
  on the trial widths (a new one invalidates the second along the path), so the result never
  depends on earlier layouts and equals one from scratch. Subtrees without wrapping use the
  first for both. A subtree measured without its font is `transient`: measured again by
  every layout. Invalidations and removals that observers cause while a layout runs wait for
  its end. From scratch: the first layout of a root, another content scale, and
  `updateLayout` by hand (which also drops what was kept for that root). A node goes with
  its entity (observer on `LayoutInputs`).
- **Layout transitions** (`layout_transition.cpp`, `LayoutTransition`). World transforms are
  parent × (offset + local), where the offset of a child decays: offset at the start ×
  (1 - ease(time passed / seconds)). An offset of its size decays by the same factor and is
  added to `LayoutRect::size` where the entity is drawn, clipped and hit (never below 0).
  So is every distance between two edges in a container linear in the same factor, and a gap
  that is the same at both ends is the same all the way; for that, a move that begins restarts
  all offsets of its container from what they are. The offsets are in a hash map by entity id beside the
  world; while it is empty the scene pass runs the function that does not look. When layout
  is stable (`updateLayoutTransitions`), and only in frames that laid something out, each
  container with the component goes through its children and compares their positions and
  sizes with those of its last look, kept in child order (a cursor finds them; a hash map is built only
  after the first one out of order): O(children). A move is the old position, less what
  scrolling moved, minus the new one, if above half a physical pixel; the offset starts at
  the move plus what was left of the last one, so what is seen does not jump. It is eased
  if the container was measured since (its `LayoutNode` tells: something inside changed),
  the window's size and scale are the same, and on both axes the size it got is the same or
  the size of its content changed too. Where something wraps, one axis leads (the width; in
  a wrapping column the height): there the size of the trial arrange and the content of the
  first measure count. Scrolling is the difference of the snapped offsets, but nothing on an
  axis whose offset was cut to a new, smaller end. What a look did not come by (another
  parent, hidden, deleted) is dropped by a round number. The content of a child that grows is
  clipped to a half plane per growing edge (`growingClip`), drawn and hit alike.
  Where a list with rows of different heights moves its scroll offset along with corrected
  heights (see "Virtualized rows"), it says so (`keepLayoutPlaces`): the next look only takes the
  new places, or the correction would look like a move. It does the same when its rows were
  laid out for another width or text size. Spacers and reused rows are forgotten each time.
- **Verification** (`LayoutCacheStats::verify`) lays every root out again in a store of its
  own and compares positions and rects; the kept nodes stay in use, so long chains of
  partial layouts are checked.

## Text

`plum/text/src/` (`slug_font_data.cpp`, `glyph_outline.cpp`, `shaper.cpp`,
`text_layout.cpp`, `text_editor.cpp`), shaders `plum/render/shaders/fs_text.sc`

- **Slug glyph rendering.** No glyph bitmap atlas: outlines are quadratic Bézier curves in a
  curve texture (RGBA16F: x1, y1, x2, y2 per texel). Each glyph is cut into horizontal and
  vertical bands; a band texture (RG16UI) lists, per band, the curves crossing it, sorted.
  The pixel shader casts one ray along x and one along y through its bands' curves only,
  solves the quadratics analytically and accumulates a winding number into antialiased
  coverage. Band counts per glyph: the fewest (up to 16) that reach the smallest maximum
  curves-per-band; identical neighbouring band lists are shared. Each contour and each
  glyph's band block stay in one texture row (the shader reads `x + i` without wrapping).
  Textures only grow (glyphs on demand); new rows are uploaded with partial updates.
- **Small text on the pixel rows** (`fitVertically`, `stemDarkening` in `text_layout.cpp`;
  applied by `BgfxRenderer::drawText`). No hinting: when the transform only moves, each
  baseline is rounded to a physical pixel edge and glyph heights are multiplied by
  round(x-height) / x-height, both in physical pixels (up from a fraction of 0.4; at most
  ±10 %). The stretch is full up to 20 physical pixels per em and fades to none at 28, where
  the rounding of the baseline ends too. The x-height is OS/2 `sxHeight`, else the top of
  "x"; fonts with neither are drawn exactly. The quad changes, not the em coordinates, so the
  shader needs to know nothing. Darkening is the shader's last step, c + d c (1 − c) on the
  coverage c, with d per vertex: 0.4 up to 13 physical pixels per em, 0 from 18 (and always 0
  for path fills).
- **Cubic → quadratic.** CFF cubics are subdivided recursively until a quadratic
  approximates each piece within 1/4096 em.
- **Shaping.** HarfBuzz per item; results cached in a hash map from (features, text) to a
  reference-counted `ShapedRun`, cleared past 4096 entries (handed-out runs stay valid).
  Hit and miss counters (`shapeCacheStats`).
- **Font fallback.** A line is split into items by the first font of the chain that has
  each character (spaces join a run only between two of its characters, combining marks
  stay with their base); each item is shaped with its own font.
- **Parts in other colors** (`TextSpan`, `Text::colors`). The line is shaped as a whole; each
  `GlyphQuad` keeps the byte offset of its cluster, and `drawText` submits every stretch of
  glyphs of one color on its own (same material, so they join in one batch). Underlines are
  boxes along `ShapedRun::spans`, one per stretch of one color. Looking up a color goes over
  all ranges of the line; without ranges nothing is looked up.
- **A read-only `TextField`** is sized like a wrapping text: the first measure takes its natural
  lines, the trial arrange notes the width it got, the second measure wraps to that. Its text is a
  layout input (`LayoutInputs::readOnlyText`); an editable field's is not, so typing lays out nothing.
- **Links in a text** (`TextSpan::url`, `links.cpp`). `detail::textAreas` gives the boxes of a byte
  range, one per line, from the same line placement that draws the text. After each layout every
  link's boxes are matched to invisible child entities by (range, number of the box): kept ones
  are moved, missing ones made, the rest deleted. Picking and focus then see ordinary entities.
- **Parts in other fonts** (`TextSpan::font`, `FontRange`). They join the choice of fallback
  fonts: a character in a range takes the range's font if that has it (spaces too), else the
  chain's. So a line is one `ShapedRun` whatever its fonts, and direction, line breaks and
  carets come from all of it. `ShapedGlyph::font` counts on behind the chain (`glyphFont`).
  The cache key gets the ranges with each font's *identity*, a number never used twice and new
  after `reload()`; runs do not own the fonts, which could otherwise keep each other alive.
- **Bidi** (`bidi.cpp`). The Unicode bidi algorithm (UAX #9): P2/P3 (or a given direction), the explicit
  controls with a stack of at most 125 levels (X1–X8), then per isolating run sequence (BD13) the weak
  types, paired brackets and neutrals (W1–W7, N0–N2), and the levels (I1/I2, L1). Classes and brackets are
  tables generated from Unicode's data (`bidi_data.inc`, `tools/bidi-data.sh`): 1272 ranges, looked up by
  bisection. One pass over the text looks for characters that can change an order; without any (all
  left-to-right text) that is all, and every level is 0. Otherwise the time grows with the length, except
  that brackets nested in each other are looked through once per level, up to 63. The characters X9 removes stay in the
  text and take the level before them, so they cut no word in two. `slug_font_data.cpp` then does L2
  (reversing runs per line); L3/L4 (marks, mirrored brackets) are HarfBuzz's. Levels belong to
  the paragraph: its `ShapedRun` keeps them, if any is not 0, and each line it wraps to takes its
  part of them (`TextLine::levels`), since lines are shaped as strings of their own for drawing. There
  only L1 and L2 run again (`SlugFont::shape` with a `LineOrder`). In the cache key an order stands
  before the features, behind a byte they cannot start with; texts without one (`Auto`, and all lines
  of paragraphs that run left to right only) have the keys they would have without the feature.
- **Line breaking** (`line_break.cpp`). When a line is shaped, libunibreak applies the
  Unicode line breaking algorithm (UAX #14, Unicode 15 data, strict: small kana do not start a
  line) to its code points. The result is stored in the `ShapedRun` as *pieces* no break falls
  into: end offset, width, and width without the spaces at the end (the body). Two
  deviations: no break inside a glyph cluster (the arrow Inter makes of `->`), none behind
  hyphens that start a word (`-5`, `--flag`; LB20a of Unicode 16). The widest body is stored
  too. A soft hyphen adds the width of "-" to what must fit when a line ends there; a run
  whose text ends with one is shaped with "-" in its place, so a wrapped line shows it.
- **Words without spaces** (`word_list.cpp`, Thai, Lao, Khmer, Burmese). To UAX #14 a stretch of these scripts is
  one word; with word lists (`SlugFont::wordLists`) the pieces also end where `wordStartsWithin` finds a word.
  - A list is a minimal acyclic automaton (DAWG) in one block of bytes, used as it is in the file (format:
    `tools/words/word_list.py`): 4 to 5 bytes a word. An edge is a letter's number, two flags and the distance to its
    state; looking up reads a state's edges in order. Every read is checked, so a damaged file gives wrong words at worst.
  - Per stretch, dynamic programming from its end: for each place a word can start (not before a mark, a vowel that
    belongs to the letter before, or a stacked letter) the split of the rest with the fewest characters in no
    word, then the fewest words, then the longest first word. Time: length × longest word (64 at most) × lists.
    ICU goes from left to right and looks three words ahead.
  - What no list knows becomes one word as long as it goes on; a single letter joins its neighbour, and signs of repetition
    stay with their word.
  - A run keeps the result with its pieces, so it is computed once per shaped text. Text of other scripts
    costs one comparison per character, and only while a list is loaded.
- **Line wrapping** (`wrapLines`): greedy over the pieces, so its cost for cached text is one
  addition and comparison per word, not per character. A paragraph that fits takes none. A
  piece goes on the line when its body fits; a line ends behind the last piece that may end
  it. A body wider than the line is split between grapheme clusters (UAX #29, also
  libunibreak). The minimum width of wrapping text (`narrowestWrap`) is the stored widest
  body, the very number `wrapLines` compares, so at that width no word is split.
- **The caret at a wrap.** Where a line wraps without a space, one offset is both its end and
  the next line's start. `TextFieldState::caretLineEnd` holds that offset after End, a click
  behind the line or Up/Down to its end; while the caret is still there, `textFieldCaretLine`
  answers with the first of the two lines.
- **Carets.** Each cluster's edges from its glyphs; characters inside one cluster
  (ligatures, combining marks) share its width evenly. Hit testing picks the nearest caret
  (carets are not monotonic across direction changes). Bidi controls in a cluster get no share.
- **Text editor.** Caret and selection are UTF-8 byte offsets on code point boundaries.
  Undo is a stack of snapshots (text, caret, anchor; at most 200); typing groups into words.

## Rendering

`plum/render/src/` (`draw_list.cpp`, `damage.cpp`, `path.cpp`, `stroke.cpp`, `atlas_packer.cpp`,
`bgfx_renderer.cpp`, `bgfx_quad_pipelines.cpp`, `bgfx_image_atlas.cpp`), `core/slot_map.hpp`

- **DrawList.** Quads (boxes, glyphs, images, stroke pieces, elements with a material) are collected per frame, stable-sorted by
  (layer, stack, z, material), then cut into batches on a change of kind, layer or
  material, or after 16 384 quads (16-bit indices). Vertices go into bgfx's per-frame
  transient buffers; one draw call per batch. Quads entirely outside their clip are dropped
  before sorting.
- **Materials** (`DrawList::addMaterial`, `shaders/material.sh`, `material_main.sh`). An element
  with a program's shader is one quad of its own kind: 136-byte vertices whose four corners carry the
  element's half size, radii, time, four parameters, color and image rectangle, so different
  parameters need no uniforms and share a batch. It sorts with the boxes (material 0), so scene
  order holds between both; which shader and texture it uses is kept beside it and is no sort key,
  only another reason to end a batch: a run of elements alternating between shaders
  costs a draw call each. The engine's `main()` around the program's `material()` computes the
  outline's and the clips' coverage as the box shader does, turns the returned sRGB color into light if
  the renderer mixes light, and multiplies by alpha and coverage. The time is taken modulo an
  hour (what a float counts in about 0.25 ms steps) and is 0 for shaders that do not use it, so
  their vertices, and with them their damage, stay as they are.
- **Nine-slice images** (`sliceGrid` in `draw_list.cpp`). Borders larger than the source region
  are scaled down to it per axis; then one factor for both axes, min(1, width / (left + right),
  height / (top + bottom)), makes them fit the rectangle. That gives four lines per axis, in the
  rectangle and in the texture. The 16 points are turned and transformed once and shared by up
  to nine quads (empty ones are left out), so neighbors meet in the same floats and no seam
  shows; each quad is clipped and damaged on its own, all in one batch.
- **Repeated images** (`cutIntoSpans`, `DrawList::addTiles`). An axis that repeats has its middle cut into copies:
  a copy is as long as the middle's source times the borders' factor. *Round*: n = max(1,
  round(room / copy)) copies of room / n. *Repeat*: one copy at floor((room − copy) / 2), as many before
  it as reach the start, as many after it as reach the end; the outer ones show part of the source. Images
  that only stretch never come here. More than 510 copies along an axis stretch, and so does the
  middle when across × down is above 4096. Columns × rows share their corners as nine quads do. Filtering at
  a copy's edge would mix in the texels beside it in the image, so the source is inset at both ends:
  by half a texel at the image's size and above, below it by 2^k × clamp(1 − 0.02 / w, 0.5, 1) texels, k
  the finer of the two mip levels mixed and w the weight of the coarser (at most 1 % of what is beside
  the copy comes through; the level goes by the axis drawn smaller), and by nothing when texels and screen pixels are the same size and
  the copies start at whole ones.
- **Clip chains in the shaders.** Clips form a tree per frame: each `Clip` has a rect, an
  optional shape (a rounded rectangle in a container's own coordinates) and a parent. The
  DrawList keeps a clip table (`clipTexels()`: 5 RGBA32F texels per clip: rect cut to the
  parents' rects, the window-to-shape map's two rows with the parent row and a shape flag,
  half size, radii), deduplicated by a hash map over the clip's value; a one-entry cache
  catches runs of draws with the same rect. Vertices carry only their clip's row (4
  bytes). The fragment shader walks the chain (`clip.sh`, up to 8 levels; deeper chains
  are cut, their rect still holding the outer rectangles) and multiplies the coverage of
  each level: clamp(0.5 − d / pixel size) for the rect (d = distance outside it) and for
  the shape (d = rounded-rectangle distance of the pixel mapped into shape coordinates;
  pixel size from the window position's derivatives times the map's scale). Clip changes
  do not break batches (sandbox 41 → 25 draw calls, `ui_bench` 22 → 3), and nested rotated
  and rounded containers clip exactly at every level. The scene pass registers a clip for
  each rotated or rounded scroll container (and `ClipsChildren` entity), chained to the
  one above, and narrows a plain rect for the others (`clipping.hpp`, `childClipSize`); a rounded
  image (`ImageVisual::cornerRadii`) in view gets one of its own, the innermost, for its one draw;
  picking tests each container on the way down.
- **Rounded boxes and shadows.** Per-pixel signed distance to a rounded rectangle;
  coverage = clamp(0.5 − distance / pixel size), the pixel size taken from the derivative
  of the local position, so rotated boxes stay antialiased. Blur: Gaussian across the edge
  through an `erf` approximation (max error 1.3e-4) of the same distance.
- **Paths.** Subpaths of line, quadratic and cubic segments (`path.cpp`). B-splines become
  Bezier segments exactly: for each knot span, Bezier control point j is the spline's
  blossom at (u_i × (d − j), u_{i+1} × j), computed with de Boor's algorithm taking one
  argument per level; open splines use clamped uniform knots, closed ones repeat the first
  d control points with uniform knots. `flattenPath` turns a subpath into quadratic pieces:
  cubics split into n equal parameter ranges with n from the cubic-to-quadratic error bound
  (as for CFF glyphs), every piece then halved until it turns by at most 45°, so a pixel
  near it has one nearest point. Arc lengths by 5-point Gauss-Legendre; length → parameter
  by Newton steps kept in a bisection bracket. A piece starts at a corner where two path
  segments meet with tangents more than 2° apart.
- **Strokes** (`stroke.cpp`, `curve_fragment.sh`). One quad per quadratic piece: a rectangle
  along the chord around the control points, grown by the half width, the reach of its
  ends (miter tip, square cap) and a pixel. The fragment shader computes the distance to
  the quadratic and the parameter t of the nearest point in closed form (the cubic
  equation, Inigo Quilez's formulation; pieces whose bend |p0 − 2 p1 + p2|² is under
  3 % of the squared chord take three Newton steps from the chord's nearest point instead,
  as the cubic loses its precision when a curve straightens), the half
  width at t, and coverage as the overlap of the pixel's footprint with the band
  [−w, w] (thin strokes fade with their width). Pixels past a squared-off end (butt or
  square cap, miter or bevel join) measure from the end's tangent line instead. Joints
  between pieces are split along the bisector of the two tangents with a hard cut by pixel
  center, so each pixel belongs to one piece: translucent strokes do not darken at joints.
  With round ends on both sides the halves form a round join; squared-off ends form a
  miter, and a bevel (or a miter past its limit) adds an antialiased half plane at
  w cos(φ / 2) along the outer bisector. Caps are antialiased half planes. Width and color
  stops split pieces where they fall, so each piece interpolates between its ends. Dashes:
  arc length at t from the cubic Hermite through the piece's start length, end length and
  end speeds; the signed distance to the nearest dash interval (two dash/gap pairs, ±1
  period) cuts the band, or with round caps the distance to the dash's stretch of the
  center line replaces the band distance. Footprints hash the vertices like other quads.
- **Fills** (`path_fill.cpp`). A filled path is a Slug glyph: its flattened subpaths (open
  ones closed by a line) become contours, mapped into [−1, 1] around the bounds' center
  with y up (Slug's curve texture holds half floats: about 1/4096 of the path's size).
  `PathFills` builds each distinct outline once into a `SlugOutlineSet` (the font builder
  without a font: appended curve and band texels) and finds it again by a hash of the
  normalized curves, so a shape drawn at other places or sizes reuses its glyph. The quad
  is the outline's bounds plus one window pixel, drawn by the text shader (nonzero
  winding, antialiased from the em-space derivatives) with its own material. At the start
  of a frame, when the outlines the last frame did not draw hold most of the curves and
  the data spans more than four texture rows, the set is rebuilt from the drawn ones and
  uploaded again whole.
- **Hits on paths** (`path_hit.cpp`, `hitsPath`). Fill: the winding number from the signed
  crossings of a ray to the right. A segment whose control points all lie on one side of the
  point crosses like the line between its ends; only one whose bounds hold the point is halved
  (de Casteljau) until its halves do not. Crossings are counted by which ends are below the
  ray, so they add up over halves and segments without gaps. Before anything
  else the path's bounds are tested, which `Path` keeps up while it is made. Stroke: one bounds
  test per segment, grown by the stroke's reach; only then is the path flattened and the nearest
  point of each piece (`quadraticDistance`) compared with the half width there, joins and caps
  by the same shapes as the shader's. For the least width in window pixels the piece itself is
  taken through the transform (a quadratic stays one), which is exact under uneven scales.
- **Chains** (`path_chain.cpp`). `placeAlongPath` walks each flattened subpath by arc
  length (`samplePath`: binary search over the pieces' start lengths, then length →
  parameter in the piece); closed subpaths round length / spacing to a whole count. Chord
  mode samples both ends of a link and places it on the chord. `imageStripQuads` samples
  each piece at most `step` apart (and every 0.15 rad of turn), adds the points where a
  copy of the image ends, and joins consecutive samples into quads with u running 0 → 1
  over each copy; at corners the edge offset is the miter (normals averaged, scaled by
  1 / cos(φ / 2), at most 4), so neighbouring quads share their corners. The quads go
  into the image pipeline with arbitrary corners (`DrawList::addImageStrip`).
- **Premultiplied alpha** everywhere (blend ONE, INV_SRC_ALPHA).
- **Linear blending** (`ColorBlending::Linear`; `color_blending.hpp`, `color.sh`). Light is
  multiplied by alpha and then kept as an sRGB value in 8 bits, enc(dec(c) × a), in vertex
  colors, images and canvases alike, so dark colors keep their steps and opaque ones their
  bytes. The vertex shader decodes the vertex colors (per vertex, not per pixel); textures and
  canvases are in an sRGB format, so the GPU decodes and encodes around filtering and blending.
  Gradients would run through light then: their corner colors keep the ordinary packing and a
  mark (a negative clip row; for strokes two ends that differ), and the fragment shader
  (`fs_box_linear.sc`, `fs_curve_linear.sc`) converts the interpolated color, c / a decoded
  times a. Mipmaps average light, with tables
  (256 values to light; 16 385 steps of light to bytes).
  Text adds `linearBlendingWeight()` to its stem darkening: +0.6 for black to −0.4 for
  white, by the color's luma, in coverage + d × coverage × (1 − coverage) with |d| ≤ 1.
- **Image atlas.** 2048×2048 pages; a guillotine packer (binary tree of free rectangles):
  best area fit, the cut that keeps the larger leftover piece whole, freeing merges sibling
  leaves back. 8-texel edge-repeating gutters stop filtering from mixing neighbours.
  Mipmaps by a 2×2 box filter on premultiplied colors. Images over 512 px get their own
  texture.
- **Slot map.** Image ids are slot index + generation: stale ids are rejected instead of
  drawing whatever reuses the slot.

## Partial redraws

`plum/render/src/damage.cpp`, `draw_list.cpp`, `bgfx_renderer.cpp`

- **Footprint per quad** (after sorting): a hash (FNV-1a over 8-byte words with a
  shift-xor) of everything that decides its pixels (vertices without their clip row,
  kind, layer, stack, material (a shader's handle included), image id, and the hash of the clip chain's contents, so a
  clip landing in another row changes nothing), its screen bounds within
  its clip, and for opaque unrotated boxes without blur the area it fully hides (its rect
  minus the largest corner radius and a pixel of edge).
- **Matching frames.** A hash map from hash to the previous frame's quad indices; the k-th
  occurrence of a hash pairs with the k-th, in about linear time. Unmatched quads, in either
  frame, are damage.
- **Occlusion.** Damage is dropped when an unchanged opaque quad drawn later contains it
  (a linear scan over the few opaque quads). When changes times opaque quads exceed 65536, a grid of
  16x16 cells over the window lists the opaque quads by the cells they reach: one that contains the
  damage contains its top left corner, so only that corner's cell is asked. Quads reaching over more
  than a quarter of the cells stay in a list of their own, asked first. The answer is the same.
- **Merging rectangles.** When there are more than 64, first one per 64-pixel grid cell;
  then greedy merging while two overlap or touch or their union adds little area; then the
  cheapest pairs until at most 8 remain. The result is disjoint, so each area is cleared
  (an opaque quad cut by the scissor) and drawn on its own: every batch whose bounds reach
  it, with scissor = area ∩ batch bounds (the shaders apply the clips). More than 60 % of
  the window: one full redraw. Boxes under a clip chain with a shape count as hiding nothing.
- **Canvas.** The frame lives in an RGBA8 render target, copied to the window without
  blending (rows flipped where render targets start at the bottom, OpenGL). With linear
  blending every frame goes through it, partial redraws or not, since windows are in a plain
  format. Metal, Vulkan and Direct3D read the canvas as plain bytes for the copy
  (`BGFX_TEXTURE_SRGB_MUTABLE`); OpenGL, OpenGL ES and WebGL have that as extensions at best, so
  `fs_present.sc` turns light back into sRGB values there. The same shader fits a canvas to a
  host's frame buffer of the other kind (colors divided by alpha, converted, multiplied again).
- **Kept frames.** No damage means no copy and no `bgfx::frame()`: the window keeps its
  last presented image. Forced presents: the window reports lost content (refresh, restore,
  resize), a screenshot is requested or in flight, resource commands are queued (uploads,
  releases: bgfx's command buffer must not fill across skipped frames), or debug outlines
  are on screen and must be erased. A presented frame is shown by its own `bgfx::frame()`
  (`BGFX_RESET_FLIP_AFTER_RENDER`): by default bgfx shows a frame at the start of the next
  one, so the last changed frame stayed unseen while frames were kept.
- **Several windows (surfaces).** Everything above is per window: each `Surface` has its
  own draw list, clip table (a texture of its own: bgfx applies texture updates before a
  frame's draws, so one shared table would hold only the last window's clips), canvas,
  previous footprints and redraw areas. Fonts, images and shaders are shared. At
  `endFrame` every surface begun in the frame is built and planned; one without damage is
  not drawn into at all (its swap chain is not touched, and bgfx's Metal backend presents
  only drawables a view used, so the window keeps its picture), and `bgfx::frame()` runs
  once for all windows, or not at all when none is drawn. Views are handed out per frame
  in order (per drawn window: a clear view, one per layer used, a present view) instead of
  fixed ids (layer N was view 1 + N), so bgfx's view order keeps each window's passes in
  order and the 256-view limit applies to the layers used in all windows together. Views the
  program reserved (`reserveViews`) are the first ids, so its frame buffers are drawn before.
  Because a view's role changes between frames, every use sets its clear flags, frame
  buffer, rect, transform and mode. Screenshots are matched to requests by name (bgfx
  delivers them in its window order).
- **Texture surfaces.** A surface without a window ends at its canvas: the canvas is the
  texture of an image, so a frame without damage costs nothing there either. It is cleared
  to transparent by quads that replace instead of blend. `endFrame` orders the surfaces so
  that each comes after the textures it shows (depth-first over the texture surfaces its
  draws named; each surface once, so two that show each other use last frame's picture of
  one), and builds, plans and submits them in that order.
- **Embedded in a host's frame.** The main surface is a frame buffer whose picture is the
  host's and new in each frame. The canvas still keeps the UI and gets only the damage; it is
  cleared to transparent and blended over the frame buffer each frame (premultiplied), a
  frame without damage included. Views come from the range the host gave, textures from one of
  their own if there is one (`ViewPool`). `bgfx::frame()` is the host's: what was removed
  while queued draws used it is released at the next `beginFrame`.
- **Content versions.** The same id and uv can show new pixels. `ContentVersions` counts per
  image id how often that happened (ids without an entry: never), and `DrawList::build` puts
  the count into the footprints of that image's quads: they no longer match the last
  frame's, so the places that show the image are damage. A texture surface counts up when its
  own plan has damage, before the surfaces after it are built, so they follow in the same
  frame. An external image (a texture of the program's own) counts up when the program calls
  `imageChanged`, which also forces a GPU frame when nothing shows the image, as the program's
  uploads and draws wait in bgfx's command buffer. The map is empty in programs without such
  images and is not looked at then.

## Frame loop

`plum/app/src/application.cpp`, `plum/platform/src/glfw_native.cpp`, `plum/ecs/src/frames.cpp`, `ui.cpp`, `after_events.cpp`,
`bindings.cpp`, `ui_thread.cpp`, `animation.cpp`, `plum/core/include/plum/core/state.hpp`

- **On-demand frames.** An event-driven loop: frame requests reduce to the earliest
  deadline (one value in the `FrameDemand` singleton, then `Application::nextFrameAt_`);
  the loop sleeps in `waitEvents` until input or that deadline. A fixed number of settle
  frames (3) follow input. A frame-rate cap (120 focused, 30 unfocused) backs up vsync.
- **Pacing without vsync** (Wayland; `glfw_window.cpp`). Before presenting, the renderer asks
  for a `wl_surface` frame callback, at most one per window at a time; the loop begins the next
  frame when fewer callbacks are out than at the last present, or none. One answer is enough: a
  window nobody sees gets none and must not hold up the others. With no answer at all, 50 ms.
- **Frames inside the OS's event loops** (macOS: AppKit tracks a held title-bar button or a
  live resize in a loop of its own, in `NSEventTrackingRunLoopMode`, inside our
  `glfwPollEvents`). A `CFRunLoopTimer` (1/60 s) added only to that run-loop mode hands
  every window its input collected so far and runs the part of a frame after polling;
  `Application` ignores ticks outside `run()` and during its own frame (re-entrancy).
  The timer never fires in the default mode, where our own loop runs.
- **Pause-aware clock** (`Application::seconds()`): wall-clock time minus paused time. A
  pause starts at the first loop iteration that finds no window visible and ends at the
  next drawn frame; its length is added to a running total. In a browser, which stops
  calling a hidden page, a gap of more than 0.5 s between calls counts as a pause too.
- **Field animations** (`animate`). One singleton maps each entity id to its tracks (one
  per field), outside the entities so that adding one inside an event handler is not
  deferred by flecs; dead entities are dropped on the next update. A field is a pair of
  type-erased read/write functions over a `vec4` (float to vec4 by components), identified
  by a hash of (component type, member offset) or of a name. Per update each track is
  stepped and its new value collected; the writes (`ensure` + `modified`) and the
  `AnimationFinished` events come after the entity's tracks, so observers may start or stop
  animations. *Tween*: the time since its first update minus the delay gives the run
  (floor of time / duration) and the fraction in it, reversed on odd runs for a yoyo, then
  eased and interpolated; past the last run it writes the exact end value. *Keyframes*: runs as a
  tween's; the frames are sorted by time once (stable), and a binary search finds the pair around
  the fraction, between which it interpolates with the later one's easing. Between equal values it asks for
  its next frame when they end. *Rate*: value +=
  rate × (time since its last step). *Transition* and *Spring* follow changes by keeping
  the last value they wrote: a field that differs from it was set by code, which becomes
  the target, and the shown value is written back (exact comparison, since only the code's
  change makes them differ). `updateAnimationTargets` repeats that check after the frame's
  handlers, so a change made by a click is never drawn before the move starts. A
  transition interpolates from the shown value with the elapsed fraction; a spring
  integrates semi-implicit Euler (velocity first) in steps of at most 1/240 s, snaps to the
  target after a gap of more than 1 s, and rests once offset and speed are below
  `precision` per component. `ease::cubicBezier` finds the curve parameter for x by
  bisection (24 steps; x is monotonic for x1, x2 in [0, 1]).
- **UiSystem order**: posted functions, animations, bindings, modals onto the top layer, the Ctrl+click filter,
  scrolling, layout (changed roots), widgets, world transforms, pointer, focus, text
  fields, queued actions, bindings again, followed animation targets; then, when handlers or bindings changed layout inputs or a widget component
  (an `OnSet` observer per widget type sets a `WidgetsChanged` flag, cleared after the
  first widget pass: a menu opened, a switch toggled), layout (changed roots), widgets and
  world transforms once more, so the frame never draws a stale layout or a popup a frame
  late. Snapped items are put onto their points after every world-transform pass and once
  more at the very end (a node dragged in the pointer step carries its items in the same
  frame); `PathThrough` paths follow their points after that (before the accessibility tree).
  Both times layout and widgets alternate until a layout pass finds nothing changed (at
  most 4 rounds), since widgets create parts (a rebuilt tab bar) that need layout. The
  repeats after widgets compare no inputs: they lay out only roots marked dirty
  (structural observers, and `setLabel` for the widgets' text changes). The pass after
  the events runs only in frames with input that can run handlers (keys, text, button
  changes or a held button, right clicks, the wheel, queued `afterEvents` actions), so
  pointer motion and animation frames cost one comparison, as before.
- **States and bindings** (pull-based reactivity with automatic dependency tracking, as in
  Slint properties or SolidJS signals). A `State<T>` is a shared cell with a version
  counter; every change also bumps one global counter. A computed binding runs its function
  with a thread-local "current reads" list installed; `State::get()` appends (cell, version)
  to it (deduplicated by a linear scan: bindings read few States). The binding is current
  while every recorded cell still has the recorded version, so a quiet binding costs one
  comparison per State it read; reads are re-collected on each run, so dependencies follow
  branches. A two-way field binding remembers the value it last wrote and the State version
  it last saw: a new State version writes the field (code wins a same-frame conflict), else
  a field that differs from the written value was changed by the user and is written to the
  State. `updateBindings` collects (entity, binding) pairs first (bindings may change
  components or delete entities), runs them, and repeats while the global counter moved
  during a round (bindings that set States) or bindings were created (rows made by
  `bindEach` bring their own; a global counter of created bindings), at most 8 rounds.
  `nextFrameIn` returns 0 when the global counter moved after the last pass.
- **Keyed list reconciliation** (`bindEach`, `detail::EachBinding` in `bindings.hpp`, like
  React's keyed children or SolidJS's `<For>`). The binding keeps its rows as (key, entity,
  item State, index State, version it last gave the item). Each update first writes rows'
  own item changes back into the list (only if the list's version is the one it last saw:
  otherwise the list wins). When the list's version moved (or a row entity died), it
  builds a hash map key -> old rows (a vector per key, so equal keys match in order),
  walks the new list, takes the next unused old row for each key or calls `makeRow`, and
  sets each kept row's item State (for types with `==`, an unchanged item changes nothing,
  so the row's own computed bindings stay quiet) and index State. O(n) per change plus
  O(rows) version checks per quiet update. Order: `detail::placeRows` (bindings.cpp) walks
  the container's children once, emits all rows as one run at the place of the first old
  or new row, keeps the other children where they were, deletes rows no longer listed and
  calls `ecs_set_child_order` once, only when the order differs (then marks the layout
  dirty). Rows are made in `updateBindings`, outside event delivery, so deleting a row from
  its own button's click handler is safe.
  With `FocusMovesToNextRow` the focus of a removed row is handed on before (`moveFocusToNextRow`):
  climb from the focused entity to its row, note its place among the row's focusable entities, and
  walk the old rows from there forward, then backward, to the first that stays and has any. Lists
  and tables (`handFocusOn`) walk the old keys instead, as rows exist only in view, and the item
  found gets a row. O(rows) or O(items), only when a row with the focus goes.
- **Steps of what is linked** (`ui.cpp`, `internal/ui_steps.hpp`, `linked.hpp`). `UiSystem::update`
  is one fixed sequence. Those of its steps that belong to widgets and templates it calls through
  two tables of functions, null when the program does not link them, each named at its place
  (templates and behaviors to their instances first in the frame and after the events; the widgets
  after each layout). The tables reach the core before `main()`, from a variable in an object
  file of each library (`widgets_linked.cpp`, `templates_linked.cpp`) that CMake links into the program itself.
- **Several windows** (`ui.cpp`, `native_window_host.cpp`). The main window's root and each `NativeWindow` entity
  are window roots. `UiSystem::update` runs the world-wide steps once (posted functions,
  animations, bindings, modals, queued actions) and the per-window ones for each window
  with that window's input: the Ctrl+click filter, scrolling, pointer, focus and text
  fields keep their state per window (`WindowInput`); text fields take only their own
  window's pointer (root filter), a focus request is taken by the `FocusManager` whose
  window holds the target, and the `PointerPosition` singleton is written by the window
  the pointer is in. Layout and widgets run once over all windows: each window's layout
  roots get its `WindowViewport` size, and widgets read the size of the window their entity
  is in (`viewportOf`: the top ancestor's), so popups flip and windows stay in view per
  window. `draw` submits each window's scene after `beginSurface` of its renderer surface.
  `NativeWindowHost::sync` makes OS windows and surfaces for new entities, removes those of
  deleted ones (surface first; the main window gets the focus back when the removed one
  had it), grows a window to its root's `LayoutRect::contentMin` from the last layout and
  gives that to the OS as the minimum size, applies title and size changes, writes back
  user resizes and then, after that loop, turns close buttons into `CloseRequested` (the
  handlers may delete other windows: every later step skips dead roots). The newest shown `NativeWindow` with
  `Modal` is application-modal: the other windows' frames get a pointer without buttons,
  wheel or `inside` and no events (their real button state is kept, so a held press
  brings the dialog forward once); removing it focuses the main window. Each native window
  has its own screen-reader connection (`IAccessibility::forWindow`) and tree sender.
- **Tear-off tabs** (`widgets/tabs.cpp`). A detachable tab's `DragEnd` (with the release
  point, as the dragged tab itself stays on its bar's axis) checks the point's distance
  outside the bar's rect (40 px). The request is sent through `afterEvents`, after a
  reorder in the same release has renumbered the tabs: the release point goes to screen
  coordinates through the source window's `WindowViewport` (origin and scale from
  `IWindow::toScreen`), then into each other detachable bar's window (same group) and
  through the inverse of the bar's world transform into the bar's own coordinates (as
  drags do), so a turned or scaled bar is hit where it is drawn; the insertion index counts
  the tabs whose middle (mapped into the bar the same way) lies before the point along the
  bar. Tearing off measures the pointer's distance from the bar as drawn: the point in
  the bar's coordinates, clamped to its rect and mapped back, so 40 window pixels on a
  turned or scaled bar as on an upright one.
  Requests travel along `TabsOrigin` links to the original `Tabs`. `detachTab` builds the
  new window's `Tabs` whole (inside a handler, flecs defers operations, so a later
  `has<Tabs>()` on the new entity would be false) and returns entities bound to the real
  world, not the handler's stage. `moveTab` places the page among the target's pages at
  once, or after the events when the reparenting was deferred (the page's parent has not
  changed yet). Torn off a stack of a `DockSpace`, the
  `Tabs` stands in a `DockSpace` of its own in the window, whose `TabsOrigin` leads to the first one
  (`tabsHome` goes up through both). Bars and docks take a drop only in the window in front at
  that point (`windowAt`): the highest `WindowViewport::raised`, a count of openings and focus
  changes, as systems do not tell the order; windows inside the page by their draw order. A
  `DetachedTabsWindow` without tabs is deleted after the events; `UiSystem`
  skips window roots deleted during the frame. The close button of a `DetachedTabsWindow`
  (OS window or in-page ×) sends `TabCloseRequested` for each `Tabs` under it from the last
  index to the first, so closing one leaves the indices still to come valid.
- **Native windows without OS windows** (`in_page_windows.cpp`, in `plum_widgets`): when the window system
  cannot make windows (browser) or there is none, each new `NativeWindow` entity is
  reparented under the main root and given the in-page window's components and a title
  row (placed first) once; afterwards it is ordinary scene content. A torn-off tab's
  emptied window is found as the nearest `DetachedTabsWindow` ancestor (no longer always
  the window root).
- **Posting from other threads.** `UiPoster` holds a shared, mutex-protected vector of
  functions plus a wake function; `post` appends under the lock and calls the wake function
  under a second lock of its own; `runPosted` swaps the vector out under the first lock and runs it
  on the UI thread; when one throws, those after it go back to the front of the queue. Replacing the wake function takes the second lock, so it returns when no thread
  is in the old one. The end of the world closes the queue: it takes no more, what is left is
  destroyed on the UI thread, and the wake function goes.
  The GLFW wake is an atomic flag (read as input by the next poll) plus
  `glfwPostEmptyEvent`.
- **Deferred work.** `afterEvents`: a FIFO of actions run after the frame's events (rerun
  until empty, at most 64 rounds), because flecs cannot create observers for an event or
  delete an ancestor of its entity while delivering it. `FocusRequest`: a singleton the
  FocusManager applies once. Both singletons exist from registration on, so writing them
  is never a structural change.

- **Keeping windows on screen** (`keepOnScreen`, `platform/window.hpp`): the monitor is the
  one whose work area overlaps the window's outer rectangle (frame included, from
  `glfwGetWindowFrameSize`) most, else the primary; the size is clamped to its work area,
  then the position so that the rectangle lies inside it. `GlfwWindow::place` moves the
  window first and measures it there, up to three rounds: on Windows its size and frame in
  pixels change with the monitor's scale. While a window is open, `ScreenGuard` compares its
  title bar's rectangle and the window system's count of display changes with the last ones,
  so an unmoved window costs no look at the monitors. It acts on work areas other than the
  last ones (sleeping displays leave the list and come back the same; an empty list is no
  reason to act), or on a title
  bar of which no work area holds a piece half its height and as wide as it is high, once
  the user has let go (while held, a frame is requested every 0.25 s, as X11 does not
  report the end).

- **Windows without a place** (Wayland, `IWindowSystem::placesWindows()`): screen coordinates
  are still what drops of torn-off tabs compare windows by. The n-th window's origin in them is
  (100000 n, 0) then (`UiSystem::windowFrames`), so a point relative to one window maps back
  into that one and lies outside all others.

- **Another scale while a window is open.** Sizes in the ECS are logical, windows have
  pixels. On Windows the window is given exactly its logical size times the new scale
  (`WM_GETDPISCALEDSIZE`), as the system's own suggestion rounds and would change the size by
  a pixel per crossing. `NativeWindowHost::applyChanges` reads no size back in the frame that
  sees another scale, since the two may not belong together yet.

- **Window messages on Windows** (`win32_window.cpp`): one wrapper around GLFW's window
  procedure per window, with a list of hooks called newest first. A message works on a copy
  of the list (shared pointers, a flag marks removed hooks), so hooks can go while it is
  handled. The wrapper goes with the last hook, unless someone else wrapped the procedure
  after us; then it stays and passes messages on.

- **Animated window states** (`GlfwWindow::Pending`): macOS animates full screen and zoom,
  so right after a request the window still reports the old state, which the two-way sync
  in `NativeWindowHost::applyChanges` would take for the user changing it back. A request is remembered
  with its time; until the window shows it (or two seconds pass) the requested state is
  reported. A window in full screen is not counted as maximized (macOS reports it zoomed).

## Accessibility tree

`plum/ecs/src/accessibility.cpp`, `plum/accessibility/src/accesskit_nodes.cpp`, `accesskit_window.cpp`

- **Building.** One depth-first walk from the scene root (only while a screen reader is
  connected). Each entity is described from its components, first match in a fixed order: a
  modal, then the kinds the widgets added to the world (`AccessKind`,
  `plum/ecs/internal/access_kinds.hpp`: a vector of plain functions, asked in the order they
  were added), then the core's own (text field, button, scroll container, window, anything
  pressable, text). A described entity becomes a node and, unless it is a leaf role
  (a widget whose parts are not nodes), its children attach to it; an undescribed entity
  passes its children to the nearest node. Popups (they hang under the scene's top entity)
  are deferred and walked after the main walk under their owner's node. Node ids are flecs
  entity ids (generation included, so a recycled slot is a new node); 0 is the window. An
  entity must stay the same item while it is known: `UiSystem` notes at the start of an update
  whether a reader is connected (`accessConnected`), and while one is, virtualized rows are
  made and deleted instead of used for other items (`RowReuse` below). The
  focused node is the focused entity or its nearest ancestor that is a node.
- **Places in a tree.** `setPosition`/`setSize` of the tree's items (siblings without a row
  counted too) come from one pass over the item list the first time a row of the tree is
  described in a building (`AccessBuild::once`): a stack holds the depth and the set of each
  item around the current one; items at that depth or deeper are popped, the item joins the
  set on top and begins one for its children. O(items) per tree, O(1) per row. Positions,
  levels and indices count from 1, as in ARIA; the AccessKit adapter subtracts 1.
- **Sending changes.** The sender keeps the last sent node per id; each frame it builds the
  whole tree, sends the nodes that are new or differ (whole-node equality, children lists
  included, so a parent whose children changed goes again and removed nodes drop out with
  it) and keeps the new map. A changed activation count clears the map (a new connection
  starts from the window node). Every update is a complete, consistent change set, because
  AccessKit aborts the process on an update that names unknown nodes (the tests apply each
  update to a mirror and check that every child and the focus exist).
- **Coordinates.** Bounds are logical pixels (the axis-aligned box of the transformed rect);
  the window node carries the content scale as a transform, since AccessKit wants physical
  pixels.
- **Web mirror** (`accessibility_web.js`). The update arrives as JSON; each node is a
  `position: fixed` element keyed by id in a Map; attributes are cleared and rewritten per
  sent node, except `aria-live` and the text, which are written only when they differ (a
  region has to be live before its text changes, and the same text written again would be
  spoken again); a node's child list puts existing elements in order (`insertBefore` only where
  the position differs) and removes unlisted children with their subtrees (forgotten from
  the Map). Engine focus is applied with `focus()` under a flag, so the focus listener
  reports only focus moves made by the screen reader. Requests are polled as text lines.
- **Scrolling.** Each entity that scrolls (or whose widget has a scrolling part:
  `AccessKind::scroller`, a table's body) tells offset and range in whole pixels, and only the
  ways it can still go; the walk carries down whether it is inside a scroll container, whose
  nodes offer `ScrollIntoView`. A page is PageDown's (`scrollByPages`), a step the wheel's.
  Bringing the last existing row of a virtualized list into view moves the view on, so that
  `rowsInView` makes the 8 after it; the asked-for row stays among those in view and so
  keeps its entity.
- **Text by characters** (`access_text.cpp`). A text field's displayed text (bullets of a
  password, a composition in it) as runs: per visual line the shaped line's characters in text
  order, those inside a grapheme joined to the one before (at most 255 bytes, a length is a
  byte), a new run where the direction changes, where the next character does not stand beside the
  last one, and after 255 characters (a word's start is a byte). Positions count from the run's
  start in its direction. The runs' texts joined are the text, so that a place in it is found by
  adding up lengths; a run keeps no offsets and stays equal when text before it on other lines of
  the same height changes. A line break is the last character of its line, without width. At a soft
  wrap without a space the caret's side comes from `caretLineEnd`, as in drawing.
- **Its cost.** The world keeps each field's runs with what they were made from (text, lines, font,
  size, width, features, alignment): one comparison per field and frame. When they are made
  again, runs equal to the one at the same place before are the same objects, and a node compares
  its text by pointer. Runs are in the text's own coordinates and one matrix places them, so
  scrolling or moving a field sends one node.
- **Ids of runs.** Only the adapter makes nodes of them (AccessKit: a `TextRun` child per run,
  linked along the line, in a plain container that has the matrix). Bit 63 marks them, bits 48
  to 62 number them, the lower 48 are the field's entity (flecs uses 32 for the number and 16
  for the generation); a text of more than 32767 runs is told as a whole only. The adapter
  remembers per field which run objects AccessKit has and sends the others; the sender's
  `removed` list makes it forget fields that left the tree, as AccessKit does.
- **A run into view.** A request whose target is a run's node names the run
  (`AccessActionRequest::run`). The field scrolls by the least that shows the line; one higher than
  the field shows its top.
- **Handlers on other threads.** AccessKit calls its handlers from any thread, on Linux also
  after the adapter was freed. They get a number, look the connection up by it in a map that
  lives as long as the process, and touch only its locked part (requests, title, the scale as of
  the last frame, the window's `wake()`). A reader may connect while the UI thread has changes
  for the connection before: `AccessTreeUpdate::activation` says which one they were found for,
  and the function that makes AccessKit's update, called under the adapter's lock, leaves them
  out when it is not the present one. The next frame sends everything.
- **Requests.** The adapter queues requests and wakes the window; `UiSystem::update` turns them into the frame's input before
  pointer handling.

## Input and focus

`plum/platform/src/glfw_window.cpp`, `plum/ecs/src/interaction.cpp`, `snap.cpp`, `focus.cpp`,
`scroll.cpp`, `touch.cpp`

- **Pointer buttons.** GLFW callbacks record every button change with its position; the
  frame replays them in order, so a click shorter than a frame still registers. Pointer
  motion is sampled once per frame. With the Mac shortcut style, `ContextClicks` turns
  Ctrl+primary presses into right-button presses before anything else sees the buttons,
  remembering across frames that the button is held so its release is dropped too.
- **Drag.** The grabbed point is kept in the target's local space; each frame solves
  parent × (position + R·S·grab) = pointer for the new position, so it stays under the
  pointer while parent or target move. *Confined* drags (`Draggable::confine`) narrow the
  limits each update: the target's rect corners through its current R·S give an upright
  extent [lo, hi] relative to its position, and the position range becomes
  [max(min, −lo), min(max, area − hi)] (an empty range collapses to its lower end); the
  same limits filter snap candidates.
- **Snapping** (`snap.cpp`). After the free position (and axis locks, limits), the item's
  anchor A = parent × (position + R·S·anchor) is tested against every `SnapPoint` in one
  walk down the window's scene that mirrors picking: `Hidden` subtrees and the dragged
  subtree are skipped, clipping ancestors push their exact clip (rect, rounded corners,
  turn) on a stack and a point counts only if its world origin lies inside all of them, and
  points drawn below the active modal are left out. Distance is |inverse(point world) × A|,
  so the radius lives in the point's own units (an ellipse on screen under non-uniform
  scale). An anchor on a descendant is taken into the item's coordinates each time as
  inverse(item world) × descendant world × local: both world transforms come from the same
  pass, so their relation holds while the item itself moves. Occupancy is counted once per update from the `(SnappedTo, *)` pairs, the dragged
  item excluded. Best = smallest distance / radius, ties by draw order (layer, stack, z,
  scene order). The snapped position solves parent × (position + R·S·anchor) = point
  origin; a candidate whose position breaks the locks or limits is skipped. The free
  position is recomputed from the grab every update, so leaving a point needs no state.
  *Attachments*: `updateSnapAttachments` collects the `(SnappedTo, point)` pairs (exclusive
  relationship; flecs removes pairs whose point is deleted) and writes each item's position
  by the same equation, recomputing the item's subtree transforms; up to 4 rounds while
  something moved, so chains (an item on a socket of an item that is itself snapped)
  settle in one frame.
- **What a drag carries.** At drag start, `PointerInteraction` takes the dragged subtree
  as the first root, then adds every item whose `(SnappedTo, point)` lies under a root
  (repeated until no root is added, for chains), then every `PathThrough` entity with a
  point under a root; they get `CarriedByDrag` until the drag ends. The scene traversal
  gives a `CarriedByDrag` subtree the same z boost as a `BeingDragged` one. Computed once:
  nothing can snap to the dragged subtree while it is being dragged.
- **Paths through entities** (`path_through.cpp`, `PathThrough`). Pull, not push: no event
  reports every way a position changes (code writes, animations, a moved ancestor writes
  nothing to the point itself), so `UiSystem::update`, after the frame's last transforms and snap attachments, takes each point's
  final world origin into the path entity's coordinates (inverse of its world transform)
  and compares the list exactly with the one of the last build. Only a difference calls
  `build` and sets the `PathVisual`, so idle frames cause no damage. A missing point
  removes the `PathVisual` instead of calling `build` with fewer points.
- **Focus.** Tab order is the depth-first scene order (inside the modal when one is open).
  `OutOfTabOrder` entities are in that order but never a stop: Tab steps from the focused
  entity (stop or not) to the next stop, wrapping; with no stop at all it clears focus.
- **Focus by direction** (`plum/ecs/src/focus_search.cpp`). Works on window bounding boxes
  (each entity's area through its world matrix). A candidate lies in a direction if its centre
  does, and if it either starts past the focused box's edge or is further along than aside;
  candidates more than twice as far aside as ahead are out. The smallest
  `gap ahead + 2 * gap aside + 0.3 * distance between the centres aside` wins, the first in
  scene order on a tie. The search widens: the scroll container around the focus, outer ones,
  stacking contexts (windows), the root or modal; the first scope with a candidate decides, a
  scroll container without one scrolls while it can. Candidates that containers not holding
  the focus clip away are skipped. O(focusable entities * depth) per scope and key press.
- **Keys by character** (`platform/key_layout.hpp`, `platform/src/glfw_keys.cpp`). A
  `KeyLayout` is a table from places to keys, filled in two passes over the 47 character keys:
  the key named after each typed character (digit row: its digit), then the place's own name
  for the rest where no other entry has it. Under 13 Latin letters the table is the identity.
  The window builds it at each event of a character key; a browser's events are decided one by
  one (`keyFromBrowser`).
- **Input methods** (`platform/src/text_input_*.cpp`, `text_field.cpp`). The platform turns
  the system's UTF-16 compositions into `CompositionEvent`s (UTF-8, caret in bytes) in the
  same queue as keys and characters, with the clause being converted: on macOS the part with a
  thick underline (`NSUnderline` > 1), else the selected one; on Windows the first run of
  target attributes (`GCS_COMPATTR`); on the web the textarea's selection. The text being composed is kept beside the
  `TextEditor`; the *displayed* text is before-selection + composition + after-selection,
  and lines, carets, clicks and wrapping work on it through one offset mapping (the one
  password bullets use): offsets behind the selection shift by composition − selection,
  offsets inside either map to its start. On macOS a key is reported before the input method
  sees it, so after each key that began or ended with a composition the presses are taken
  out of the queue again, or moved behind the accepted text when the input method passed the
  key on (`settleKeyPresses`). X11's input methods send changes instead of the whole text, in
  characters (replace `removed` from `first` on, a feedback per character), which
  `XimPreedit` (`xim_preedit.hpp`) applies to a copy of its own; the clause is the first run
  of reversed or highlighted characters. There a key press is held back in GLFW until the input
  method returns it, told apart from a new one by its time stamp (returned: not later than the
  last one sent). At the end of an update each window is told the caret's
  upright bounds, and a composition whose field already took its text is canceled.
- **Keyboards on the screen** (`platform/src/text_input_web.cpp`). They change the text of the page's
  element and often send no keys. The element always holds two characters without a width; after a
  change, the common prefix of its text and those two tells what happened: each one missing is a
  Backspace, what follows is typed (a line break: Enter), and the element is filled anew. So the names that
  browsers give to changes do not matter. Keys that did arrive (GLFW reports them) are not counted twice. When a
  finger lifts within 8 px, the window asks `UiSystem` for the field there (`detail::textInputAt`: a pick by
  the last frame's transforms), so nothing is kept per frame. The canvas is moved by the least amount that
  keeps the caret, and 12 px around it, inside the visible viewport: the amount before, clamped.
- **Gamepads** (`platform/gamepad.hpp`, `platform/src/gamepads.cpp`). Read once per poll;
  each window's `GamepadTracker` compares the state with its last one and makes the button
  events. Dead zones are radial for sticks: `(length - 0.2) / 0.8` along the stick's
  direction. Without the window's focus every pad is at rest, and buttons, sticks and triggers
  held then are masked until they were seen let go. While a pad is connected and a window
  has the focus, `waitEvents` sleeps in slices of 1/60 s; a slice that ends early was ended by an
  event, a full one is followed by a comparison of the states.
- **The stick as arrow keys** (`FocusManager::followStick`). Pushed from half way, let go below
  35%; the larger axis decides, and to change between the axes the other must be 1.3 times
  as large. One held direction (stick or D-pad, the latest) has a time of its next repeat, for
  which a frame is requested; a direction taken up while gamepads are switched off has none.
- **Arrow keys on a turned control** (`localArrow` in `focus.cpp`; sliders, the color
  picker's parts, dividers). With the arrow's direction a in window coordinates and the
  control's axes x, y (the columns of its world transform, normalized), the arrow belongs to
  the axis with the larger |axis . a| and goes up it when the product is positive; within
  0.001 (turned by 45 degrees) the control counts as not turned, so each axis always has one
  pair of arrows. For an `Adjustable` control `ScrollInteraction` asks the same question, so the
  containers around it do not scroll by the arrows along its axes.
- **Focus around modals.** A stack of (modal, focus when it opened), checked each frame:
  closed modals are popped and focus returns to the earliest popped entry when nothing
  took focus since; a newly shown modal is pushed before focus moves into it. Every focus
  change raises the windows around the new focus (as a press does); popups never raise.
- **Held arrow keys** (`ScrollInteraction::heldFactor`). A repeat t seconds after its press
  scrolls wheelStep x (1 + 3 clamp((t - 0.6) / 2, 0, 1)): time since the press, not the
  number of repeats, so the system's repeat rate only scales it. Another key or a new press
  starts over.
- **Smooth scrolling.** Exponential easing towards a target (rate 18/s); auto-scroll speed
  grows linearly with the distance past the edge.
- **Fingers** (`TouchInteraction`, `touch.cpp`). A state per window: up, undecided, drags,
  scrolls. A press looks up what is under it once (the scrollable containers, innermost
  first, and the pressed entity) and stays undecided, unless nothing there scrolls or the
  entity follows the pointer itself. After 8 px the movement, taken into the entity's or
  container's own coordinates, decides by its larger axis: the entity's own drag
  (`detail::FingerDrags`), else the first container that can still move that way, else the
  first that scrolls along that axis at all (at its end: the swipe does nothing), else a
  drag. Undecided for 0.35 s, or pressed and not moved: a frame sends a context
  request, whose answer decides in the same frame between doing nothing more and, from the next
  one on, a drag. The presses held back are delivered at the place the
  finger came down. Scrolling adds each frame's movement to the offset, without easing.
  On release the speed is that over the last 0.1 s (samples once a frame, also of a resting
  finger); the glide loses it exponentially (rate 3/s) and moves by its exact integral,
  v (1 - exp(-3 dt)) / 3, so its length does not depend on the frame rate.
  A second finger ends whatever the first did (its press as cancelled). From then on the state is the
  distance of the two and the point between them; each has to change by 8 px before it counts, so panning
  alone does not zoom. A frame's zoom is log(distance / last distance) / log(1.25) wheel steps, so the steps of a
  gesture add up to its whole ratio whatever the frame rate; its pan is the middle's movement / 48.
- **Containers under the pointer** (`containersAt`, for the wheel and scroll keys). A walk
  down the scene that enters a clipping entity (scroll container or `ClipsChildren`) only
  when its exact clip contains the point (its rect and rounded corners through its world
  transform, as picking tests them), so a turned list is not hit beside it.
- **Wheel to a canvas** (`takesWheelAt` in `scroll.cpp`). Before the container chain: a walk
  up from the topmost `Interactive` entity under the pointer (`pickTopmost`, so modals and
  windows in front count) that returns the first `TakesWheel` entity, or nothing when a
  `ScrollContainer` comes first; a found one gets `WheelTurned` (the pointer mapped by its
  inverse world transform for `local`) and the chain is skipped for that frame. A text
  field under the pointer that can still scroll keeps the wheel.
- **Submenu aim** (`widgets/context_menu.cpp`). Hover moves a menu's highlight at once;
  a submenu switch (open another, or close the open one) waits as a pending (level, item)
  until the pointer rested `submenuDelay` on the clock, with a frame requested for the
  deadline. Each frame the pointer is tested against the "safe triangle" from its previous
  frame's position to the open submenu's near edge (sign test of the three edge cross
  products): inside means it heads for the submenu, so a newly hovered row does not take
  the highlight, and the pending switch's clock re-arms. Hovering a row of a deeper
  level cancels the pending switch; keys and clicks clear it and act at once.
- **Menu bars** (`widgets/menu_bar.cpp`). Each title carries a `ContextMenu` whose items are
  synchronized from `MenuBar::menus` by comparison; an open popup is made again only when its
  rows differ (labels, lines, shortcuts), check marks change in place. Only a change of the hovered
  title moves the open menu, so a resting pointer does not undo the arrow keys. Shortcuts are a
  depth-first search through the enabled items for each key that nothing with the focus used
  (`KeyFallbacks`, functions `FocusManager` calls after bubbling), O(items) per key press.
  Titles that fit: with widths w_i (each measured once), gap g and room R (the bar less its padding
  and what else is in it), all if their sum with gaps is at most R, else the longest prefix that
  leaves room for the last title "»". O(titles) when an update runs, no layout.
- **Input previews** (`InputPreviews`, `plum/ecs/internal/key_fallbacks.hpp`). Functions called for each key
  and character before it is delivered, in the order they were added, until one takes it; a menu
  that was opened but has no popup yet gets its keys so.
- **Typing to jump to an item** (`widgets/type_search.hpp`; trees, lists, dropdowns). The typed prefix is
  kept until a second passes without a character; a linear search from the item after the current one
  (from the current one for a longer prefix), going round, compares it with the texts' starts, ASCII
  case ignored, without copying them. O(items) per character.
- **The Mac's menu bar** (`plum/platform/src/system_menu_cocoa.cpp`). `UiSystem` sends the menus
  when they differ from the last ones sent. The platform keeps a tree of its `NSMenuItem`s beside them
  and reconciles by position: an item of the same kind (command, menu, line) is updated, another is
  replaced, so a menu can be open meanwhile. A choice comes back as the path of indices and
  counts only if the item there still has the label and id it was shown with.
- **Split panes** (`widgets/split_pane.cpp`). Shares r_i of the shown panes become percent
  rules p_i = 100 r_i / sum r (adding up to 100%), dividers fixed d each; the container
  overflows by D = (n - 1) d and layout's shrink (in proportion to size x shrink, shrink 1)
  takes D r_i / sum r from each pane, so pane i = r_i / sum r x (room - D) exactly, without
  a layout rule of its own, until a pane reaches its minimum. A divider drag from pointer
  p0 (along the axis, in the split's own coordinates) with pane sizes a, b at the press puts
  the boundary at a' = clamp(a + (p - p0), m, a + b - m) with m = min(minPane, (a + b) / 2)
  and rewrites only those two shares: r_a' = (r_a + r_b) a' / (a + b), r_b' = (r_a + r_b) - r_a'.
  `SplitShares{original, current}` on the split serves the double click: `current` is what the
  widget itself wrote last (a move, saved ratios), so ratios that differ from it were set by
  code and become `original`.
- **Panes too small for their content.** A pane's minimum is `minPane`, not its content's, so its
  content may be larger. `childClipSize`, which drawing, picking, focus and scrolling ask, then
  clips it like a `ClipsChildren`: a pane has the tag `detail::ClipsOverflow`, which counts only
  while `LayoutRect::contentMin` is larger than the size, so focus rings and shadows at a pane's
  edge are not cut when there is room.
- **Dock space** (`widgets/dock_space.cpp`). The tree is entities: DockSpace > SplitPane* >
  Tabs (stacks). Drop zone: the point in the stack's own coordinates (inverse world
  transform), skipped over the stack's bar; u = point / size; the smallest of u.x, 1 - u.x,
  u.y, 1 - u.y picks Left, Right, Top, Bottom when below 0.25, else Center. Docking at a
  side of stack S in split P: if P runs along that axis, a new stack N goes before or after
  S in P with r_S, r_N = r_S / 2; else a split Q {r = 1, 1} takes S's place in P (same
  index, so P's ratios hold) and holds S and N. Pruning (each widget update): an empty
  stack in a split leaves (its ratio erased); a split left with one pane is replaced by it
  (placed at the split's index, LayoutItem reset). Requests resolve TabsOrigin links, then
  the stack's DockSpace (up through SplitPanes only). Saved layout: prefix tokens, "split"
  dir n (share node)^n or "stack" selected n key^n; restore parses them (depth and counts
  bounded), builds fresh nodes bottom-up taking unplaced tabs by key (a split left with one
  built child is that child; empty ones vanish), places unsaved tabs beside the nearest
  placed tab of the stack they were built in, then deletes the built tree.
- **Tree view rows** (`widgets/tree_view.cpp`). The tree is a flat depth-first item list
  (`depth` per item; an item's subtree is the run of deeper items after it). Visible items:
  one pass with a hash set of expanded keys and a "hide below depth d" marker set at a
  collapsed item with children and cleared at the next item of depth <= d. Rows are
  reconciled by key like `bindEach` (`buildVirtualRows`, next entry), and only rows
  whose depth, arrow, icon, label or selection changed are touched (an icon's path is scaled
  when its row first shows it, or when the icons, the text size or the theme color change). A copy of what the rows were
  built from (items, expanded, selected, icons, size, indent, row count) is compared each frame:
  O(items) when nothing changed, no entity work. Parents and the keyboard's "previous /
  next / parent / first child" are walks over the visible list or backwards to the first
  shallower item, O(items). Focus follows a key a frame later (the `FocusManager` applies
  requests in its next update), so the widget keeps the key it is moving to
  (`pendingFocus`) and further keys of the same frame count from it. Arrow clicks are
  tested in the arrow's own coordinates (inverse world transform against its laid-out rect,
  the row's full height) inside the row's `Click` handler, so a press on the arrow still
  focuses the row (the arrow is not a separate `Interactive`).
- **Several chosen tree items** (`TreeView::selection`; `selection.hpp`). The model is the
  list's; the order for ranges is the keys of the visible items, collected only when Shift is
  held. `selected` and the selection's current item are kept as one: each update compares both
  with what the rows were built from and carries over the one that code changed. When the
  current item is no longer among the items, the visible items before the change are walked from
  it to the first that is still visible, else back: O(items), only then. Rows look their key
  up in a hash set made per rebuild. *What moves* (`outermost`) is one pass over the items that
  jumps over the subtree of each chosen one, so items inside another chosen one are left out;
  a target is allowed when neither it nor an ancestor is among them. `moveTreeItems` is one
  pass as well: moved subtrees go to one list with their depths shifted, the others to another,
  then the first is inserted at the target. Alt+arrows and a screen reader's moves look for the
  next sibling (same depth, before a shallower item) that does not move itself and send the
  drop; the key is remembered, and the rebuild for the changed items scrolls its row into view.
- **Virtualized rows** (`widgets/virtual_rows.hpp`; used by the tree view, `ListView` and
  `TableView`). Inside a vertical scroll
  container, the items (a tree's visible ones) are slots of one row height `h` (measured from
  a laid-out row; the tree keeps it per text size) and the container's `gap` apart. The view in the rows' container's own
  coordinates is the sum of the `Transform2D` positions from it up to the scroll container
  (layout writes them shifted by the scroll offset), so the slot range is
  `[floor((top - pad) / pitch) - 8, ceil((bottom - pad) / pitch) + 8)`, O(depth) to find.
  Slots outside it get no row; each run of `n` of them is one spacer entity `n·h + (n-1)·gap`
  high, so every row stands where it would without virtualization and the content height is
  unchanged (the range depends only on the offset, never on the rows: layout is stable).
  The slots of the keys the widget asks for (the tree: the selected and the focus-pending item)
  and of the row that has or holds the focus are always made. Existing rows are matched by key
  (a hash map). With `RowReuse::ForOtherItems` (the tree, unless a screen reader is
  connected), rows of items no longer made are reassigned to new keys before new rows are
  created (not the focused one), so scrolling touches labels instead of making and deleting
  entities; with `RowReuse::Never` (rows with handlers or typed text of their own) they are
  deleted. Then `detail::placeRows` orders rows and spacers. The tree's unchanged check
  compares the range too, so an idle tree still costs O(items) for the comparison only.
  A dragged row is the focused one, so it lasts while the list scrolls under the drag; drops
  look only inside the view, not at the extra rows.
  *Rows of different heights*: the caller works out the slots and gives `heightOf(first, end)`,
  the height of a run without rows, for the spacers; all else is the same.
  Without a known `h` (the first update) the first 32 slots are made; the widgets' layout
  rounds measure them in the same frame. Building goes over the slots with rows only, never
  over the empty runs: O(rows log rows), given a lookup of slots by key.
- **List view** (`widgets/list_rows.cpp`, which makes the rows of lists and tables, and
  `widgets/list_view.cpp`, `list_view.hpp`). A step of `updateWidgets`, before
  all other widgets (rows may hold any), not a binding: bindings run before scrolling. The
  items' keys are read once per change of the list's State into `ItemKeys`
  (`widgets/item_keys.hpp`), O(items): slot -> key is the vector itself, key -> slot a binary
  search when the keys rise, else a hash map; equal keys are told apart by their count.
  Everything else is per visible row. Each step first writes rows' own changes back (as in
  `bindEach`: the list wins when it changed itself), then finds the view (`rowsInView`,
  which also allows content before the rows and the container scrolling itself) and compares
  it, the row height, the selection and the theme's tint with the last build's; without a
  difference it ends there. A new row's bindings are run at once
  (`detail::runBindingsIn`), and the widgets' layout rounds place it: complete in the same
  frame. The measured height stays while some row has it, else it is measured anew.
- **Rows of different heights** (`widgets/row_offsets.hpp`, `widgets/varied_rows.hpp`; lists and
  tables with `fitRows` or `rowHeights()`; lists of one height never come here).
  *Places*: `RowOffsets` is a Fenwick tree (binary indexed tree) over the slots. A node holds the
  sum of the known heights of its run and how many heights in it are unknown, so a slot's top is
  `known + unknown · estimate + slot · gap`, O(log items), a height is set in O(log items), and
  another estimate is one number. The slot at a height is found by walking down the tree, also
  O(log items). It is built in O(items), when the items change; sums are doubles, exact for the
  heights layout gives. Nothing goes over all items per frame.
  *Given heights* are read for all items when the list changes or a State the function read did.
  *Measured heights* (`VariedRows::measure`): after each layout round the laid-out heights of the
  rows there are, a screenful, are compared with those kept. They are kept by item id in a hash map, also of
  items that are gone (a filter may bring them back; dropped when there are more than twice the
  items plus 1000). The estimate is `rowHeight`, or the average of the first batch, in whole
  pixels; it stays then, or each row that comes in would move the scrollbar. When the list's width or the
  text size changes, or in a table that of a column whose texts wrap, all heights are forgotten
  after the rows were laid out anew.
  *Keeping the place*: before heights change, one slot is the anchor, and the scroll offset (and
  the target of an animated scroll, with an anchor of its own) is moved by what the anchor's top
  moves. The anchor is the first row in view whose height was known: it was in view before, so rows that come
  in above it grow upwards. If none is known (after a jump) it is the first that begins in the
  view; at the very top it is slot 0. An offset that was at the end stays there: it is set far
  down and the next layout clamps it. If layout clamped the offset since the last step (rows
  turned out lower), the offset from before counts.
  *Going to an item* that has no row yet scrolls to its estimated place; while rows are measured on the
  way its key is kept, and the scroll is aimed again when the item would not be in view. Anybody else's
  scrolling ends that.
  *Pages*: down is the last slot whose bottom fits below the current row's top in one view, up the
  other way round, two lookups.
  Scrollbars lie over the content and take no width, so one that appears cannot change how texts
  wrap: there is no loop to break.
- **Table view** (`widgets/table_view.cpp`, `widgets/table_columns.cpp`, `table_view.hpp`). Two
  scroll containers, the header's row and the list view's rows, each a row of cells. The widths
  are a function of the columns, the user's widths and the room (`tableColumnWidths`), not of
  the cells (but for columns that fit, below): fixed ones and those below their minimum are taken off, the growing ones share the
  rest by weight (again after each that falls below its minimum: O(columns²) at worst), at whole
  pixels whose sum is the room rounded down. They are worked out when one of these changed and
  written to the header, to the cells of the rows there are, and to a strut in the rows' part
  (its content width also without rows). Cells have a fixed width that is their minimum too, so
  no content can move a column. Since growing columns follow the room, the total would be a
  preferred size that follows the size given; the two parts report the columns' minimums instead
  (`detail::PartLayout`, read when layout measures).
  *Columns that fit* (`SizeRule::fit()`): layout keeps the width a cell's content would like
  (`detail::naturalWidth`, a lookup in the kept layout). Each step takes the widest over the rows there
  are and the title; a column's width is the largest seen, so it only grows. It is found anew
  when the columns, the text size or the bound items change or on a double click on the divider.
  A cell that is being edited does not count. Each step then makes the header follow
  the rows' horizontal offset, or the rows the header's when only that moved (a focus reveal).
  An idle step costs a comparison of the columns and what an idle list costs.
  *Order*: `shownColumns` makes a permutation of `TableView::order` (what is no column or
  repeated left out, missing ones at the end: O(columns)), `columnPlaces` its inverse; both are
  kept until the columns or the order change. Widths, headers and cells stay indexed by column
  number; only the header's and the rows' children are put in the order shown, so layout, Tab
  and screen readers need nothing else. A row is sorted when its cells are not in order (a new
  one, or after a move). A dragged header goes after the others whose middle the pointer has
  passed, in the header's own coordinates; its own column keeps its room meanwhile.
  *Frozen columns*: their cells are the first of the header and of each row, and layout places
  the first `PartLayout::pinned` items of such a container further right by what is scrolled (a
  flag read with the preferred width while measuring; arranging others looks nothing up). A
  sideways scroll therefore lays out the rows there are once more, one of rows only does not.
  The other cells are cut off where the frozen ones end rather than covered by them: the scroll
  container's `PinnedArea` gives one more clip for the whole table, handed down beside the usual
  one while drawing, and what is tagged `SlidesUnder` uses that. Picking, wheel, focus rings and
  scrolling into view follow the same rule (`childClipStart`). Only scroll containers are asked
  for a `PinnedArea`, only entities inside one for the tag.
  *Cell cursor* (`widgets/table_cells.cpp`): the list's current item and a column number. When rows,
  columns or the cursor changed, a pass over the cells there are puts the tags on them that make
  them focusable, one of them the Tab stop: O(rows in view × columns). An observer of `Focused`
  climbs from what got the focus to the cell around it, once per change of the focus. Tab's search
  climbs from each focusable entity to look for `HoldsTabStops`, if the world has any.
  *Editing* (`widgets/table_editing.cpp`): one cell at a time, by key and column, so rows that come,
  go and move need no care. Taking a text writes through the row's State; when the list changed since
  the rows followed it, a linear search finds the item by its key, once per text taken.
- **Item selection** (`selection.hpp`). Keys, a current item and an anchor. A range is found by
  two linear searches in the items' order; adding a range and select all go through a hash set:
  O(items). The list keeps a sorted copy of the chosen keys, made when they change
  (O(k log k)), and asks it with a binary search per row; noticing a change compares the keys,
  O(k) per frame.
- **Copying a subtree** (`clone.cpp`). Depth first: each entity's ids are copied with
  flecs' copy hooks (`ecs_set_id` with the source's value; tags added), skipping `ChildOf`
  and names, flecs' own components, the engine's internal and event types and computed tags
  (except `WidgetPart`; what widgets gave the original is copied with the note of it, since the
  copy's widget finds it there); children follow in order, without observers and, below an entity
  with a `MakesParts` component, without its parts. The pairs (source, copy) are recorded.
  Then references are remapped (`redirectEntities` in `value_json.cpp`): each copied
  described component is walked by its description (structs, arrays, lists, optionals), and
  an entity in it that is a source in the subtree is replaced by its copy, looked up in a
  hash map. Texts are never touched, also when they read like an entity's path. O(described
  values in the subtree).
- **Tree drop zones** (`widgets/tree_view.cpp`). While a row is dragged, the pointer is
  mapped into each existing row's own coordinates (inverse world transform) until one
  contains it: `y < h/4` is before it, `y > 3h/4` after it, else inside it. The target is
  refused when it is the dragged item or inside it (walking the target's parents in the
  depth-first item list, O(items)). `moveTreeItem` cuts the item's run (it and the deeper
  items after it), finds the target again, inserts the run before the target or after the
  target's own run, and shifts the run's depths by one difference.

## Reflection

`plum/ecs/src/reflection.cpp`, `plum/ecs/internal/describe.hpp` (the areas' descriptions; those of what the program links),
`plum/ecs/include/plum/ecs/reflection.hpp`,
`plum/ecs/internal/value_json.hpp`

- **Descriptions** are flecs meta on each component's entity: an `EcsStruct` member list
  (name, type entity, offset, taken from pointers to members), so a component can be
  described in part (bookkeeping members are simply not listed). Types flecs cannot lay
  out are *opaque*: `std::string` serializes as a string, `std::optional<T>` and
  `std::vector<T>` as vectors through count/resize/element hooks (an optional is a list of
  zero or one values). A recursive type (`MenuItem::submenu`) gets the members before it first,
  then its list type, then the recursive member and the rest, and the list type is built once more: flecs
  copies an element's members into the list's instructions.
- **Roles** (`Reflection` component on the component's entity) classify every engine
  component; components in `plum::detail` and anonymous namespaces count as internal by
  their path. Whose a component is that nobody described (flecs', the engine's, the
  application's) is read from its path once and kept by its id in the world
  (`NameOrigins`): copies ask it for every component of every entity. A test walks all components under `plum.` after building every widget and
  fails on one without a role or a shown one without fields.
- **Field access.** A flecs meta cursor walks a dotted path (`ecs_meta_try_dotmember`) to
  the field's address and type; reading serializes from there (`valueToJson`: a walk through
  structs, arrays and lists that writes numbers itself, the shortest text that reads back the
  same, and leaves the rest to `ecs_ptr_to_json`). Before parsing, one pass over the text
  turns `\u` escapes into UTF-8 and drops the plus sign of exponents, which flecs does not read.
- **Writes are all or nothing:** the field is copied (`ScratchValue`, using the type's
  copy hook), the JSON parsed into the copy, and only a parse that consumed the whole text
  is copied back. Then `modified` (OnSet observers run as after `set`) and
  `markLayoutDirty` (the cache's input comparison would also see most in-place changes,
  but not all components are layout inputs).

## Scrolling into view

`plum/ecs/src/scroll.cpp` (`scrollIntoView`), `plum/ecs/src/widgets/tree_view.cpp`

- **Reveal:** for each scroll container around the entity (walking up the parents), the
  entity's rectangle is mapped into the container's own coordinates (inverse world
  transform, upright bounds of the mapped corners) and the offset moves by the smallest
  amount that brings it in, near edge first; along an axis where the rectangle already
  fills the view it does not move (a long row in a list scrolled sideways). Positions are taken relative to where the
  container is heading (`destination`), so a reveal during a smooth scroll does not stop
  short. Focus changes reveal at once (the focused entity is laid out).
- **Requests** from code are a tag: each `ScrollInteraction::update` walks the tagged
  entities of its window (`windowRootOf`), reveals those with a layout and removes their
  tag; the others wait (an entity made this frame is laid out after the scroll update).
  The update runs before layout, so the new offset shows in that frame.
- **Tree selection from code:** the tree view compares the selection with the one its rows
  were last built for; when it changed and no row focus is pending (keys and clicks focus
  their row, which reveals it) and the row is not focused, it asks to reveal the selected
  row, which always exists (virtualized trees keep it).

## Templates

- **Template storage** (`templates.cpp`). A template is a flecs prefab tree under the scope
  `plum.templates` (flecs makes children of prefabs prefabs, so every query, observer and
  system skips them); instances are plain entities copied with the subtree copier of
  `cloneSubtree`, each with `InstanceOf{node}` (set after the copy's reference remapping,
  which would otherwise point it at the copy itself). No flecs `IsA`: shared components
  would need every engine query to handle inherited values.
- **Change detection.** Explicit: `templateChanged(entity)` puts the template's root on a
  list in the singleton `detail::TemplateRegistry`; `writeField`, `placeBefore` and
  `placeAfter` on a prefab call it (the core through `TemplateSteps`). A
  wildcard `OnSet` observer on prefabs would mark changes by itself but costs about 50 ns on
  every `set` in the application (measured with flecs 4.2: 15 -> 65 ms per million sets,
  the same for an observer per component), so it was not used. `syncTemplates` costs one
  empty-list check per call when nothing is marked.
- **Template files** (`template_file.hpp`, `template_file.cpp`, `template_writer.cpp`). One
  text, two readers. Compiled: `node`, `use`, `variant`, `at`, `with`, `without`, `before`, `move`, `moveBefore`, `link` are function templates
  that return tuples of their arguments, applied to entities by overload resolution.
  Parsed: recursive descent with the reflection (flecs meta) as its type information, into
  a tree of items whose values are written straight into default-constructed components (not
  through JSON); the tree
  is applied after the whole text was accepted. Both use `detail::TemplateBuilder`, which
  resolves `link` paths once all entities exist and destroys the template on an error. The
  writer walks values in memory the same way, leaves out members equal to the default
  (compared as written), and prints with a line-breaking document tree (one line when it
  fits in 100 columns). Nested instances and variants are written as their differences from the
  template: what is removed first (`without`, by the paths of the template, which are the
  ones that hold when the file is applied), then recorded or differing fields, added
  components and children, these by the inherited child that follows them (`before`). Last come
  the parts that stand elsewhere (`placedParts`, see the sync below), in the order of the final
  tree, so parents go first and none can go into itself on the way: before the next sibling that
  has not moved (`moveBefore`), else at the end (`move`). `Writer::Moves` follows the paths
  meanwhile, since a part's path changes with what it is in. After them what is removed once
  a part has left it, and new part names, since every other path uses the template's: a name
  somebody still has waits until that one got its own.
- **Saving into a template file** (`template_merge.cpp`). The parser can record where in the
  text everything it reads stands (`SourceNode`, a tree of nodes, components, fields and
  values with their brackets and a normal form of what they say). Three texts are parsed so:
  the file, `writeTemplate`'s text when template and file last agreed, and its text now. The
  three trees are walked together. What says the same before and after is copied from the
  file; an atom that differs is replaced by the writer's text; between brackets the parts are
  matched and each goes on on its own. Components, fields and the like are matched by key.
  `move`, `moveBefore`, a `without` behind one and changes of a part's name count as children:
  their order matters. Children and list elements are matched by content, then by part name, then by content
  without the name (renamed), then as the neighbor behind the last match. Entities that went
  to another parent are paired first, over the whole tree and only when nothing else can be
  meant: by a part name (without one: content) that one entity before and one now has; then,
  as long as that finds any, those the walk left over on both sides, by content with and
  without the name. A pair's text is changed at its old place and put at the new one with its
  comments and the white space before its lines exchanged. The parts between
  brackets are cut into pieces (white space and comments before, the part, its comma,
  comments behind it on the line), so parts can change places, go and come without touching
  the others' comments; a new part is put on a line of its own when its neighbor has one. A
  part that is still exactly as the writer formats it is formatted by the writer again.
  Comparing before with after, not the file with after, keeps what the file says in words the
  writer does not use. The result counts only if a template built from it is written exactly
  like one built from the writer's text, and if with pairs no comment is missing that is not
  named as lost (else it is done without them); else the file is compared with the new text directly,
  and if that fails too, the file is written anew. Cost: a few parses and three template
  builds per save.
- **Template sync.** Per marked template: a snapshot (depth first: each entity's parent,
  name, ordered children and, per data component, the JSON of each described field of
  editable ones, or only its presence) is compared with the one taken at the last sync
  (taken at the first `instantiate` or sync); equal snapshots end it. Otherwise
  what differs is listed once (`TemplateDiff`: removed entities, and changed or added ones
  with their changed components), so each instance costs its walk and these. The
  instances are found (one pass per round of the sync over all `InstanceOf` with
  `EcsQueryMatchPrefab`, so instances inside other templates count, grouped by the templates
  marked in that round and made only when one of them did change) and each is mapped template entity -> instance entity by a
  walk below its root that stops at other instances of the same template. Per instance, in
  this order: it is noted which entities follow a move of the template; entities that stay but are inside of a removed one are put aside; entities of removed template entities are deleted; added template entities
  are copied under their parent's instance entity (with their new descendants only), and
  what they refer to elsewhere in the template becomes the instance's (`pointIntoInstance`;
  added components likewise);
  moved ones are reparented, each once its new parent is not inside of it (rounds until none is
  left or none can go; those are a cycle with what the instance moved itself: they stay, and a warning says so); renames applied; component changes applied; children whose
  template order changed are put in it within the slots the template's entities occupy
  (so the application's own children keep their places), then `ecs_set_child_order`. In an
  instance that is itself part of a template, an added child instead stays before the
  inherited sibling that followed it, else at the end (`anchoredOrder`): what a file says.
  Place rule: an entity whose parent is not what the template's old parent is in the instance, or
  that is out of order among its siblings there, was placed by the instance: it keeps its place, is left out of the ordering
  like an added one, and when the template moved it too, the place is recorded (the field
  "place" of `flecs::ChildOf` in `TemplateOverrides`, so copies, undo and updates treat it as
  other overrides; files and the Inspector record it at once). Out of order are the fewest
  that, put back, bring all into the template's order: what is not in a longest increasing
  subsequence (`outOfOrder`, O(n log n), after a linear check that nearly always says none). When the
  parent goes, the entity gets the template's place and the record goes. `placedParts` lists such entities for
  the writer, `changesOf` and the Inspector, after a walk without a map that finds none in most
  instances. Of two entities made from the same one, the instance's is the one in the template's place, else the
  first (`mapInstance`).
  Field rule: unchanged in the template -> nothing; recorded override -> nothing; the
  instance's value equals the new one -> nothing; equals the old one -> written with
  `writeField` (observers, layout); anything else -> recorded in `TemplateOverrides`.
  An image whose template gives no size (0 x 0) counts as equal while it has its own size,
  which the instance was given when it was set; a new path then brings the new image's.
  Entities of the template inside such JSON (in lists of structs, say) become the
  instance's before comparing and writing (`FieldMapper`): only JSON that holds something
  like an entity's path is parsed, redirected as for copies and written again. A changed instance that is itself a prefab marks its own
  template, so nested templates settle in further rounds of the same call (at most 64;
  cycles are refused when instantiating: `contains` walks the templates a template's
  instances come from). Cost: O(template entities x fields) JSON per marked template, plus
  O(instance entities) per instance and one pass over the world's instances per round;
  nothing for unmarked templates.
- **Template variants** (`makeVariant`). A variant's root has both `Template` and
  `InstanceOf{base root}`: a copy of the base's prefab tree, resolved when it is made and by
  the sync above, like an instance nested in a template. Instances are copied from the
  variant's own tree, so nothing at run time walks from a variant to its base. What it
  removed is what the base has and it lacks (nothing is recorded): a sync adds only entities
  that are new in the base. References (`Button::label`, lists
  of entities) are compared and written as entities, not as JSON: the template's targets
  mapped to the instance's, leaving out those it lacks (`mappedTargets`), against what the
  instance refers to, leaving out what is gone (`currentTargets`), so removing a part does
  not make what refers to it an override. `restorePart` copies the template's entity,
  orders the children and lets the references that followed the template refer to it again.
  `changesOf` walks instance and template together: O(entities x
  fields) JSON, for tools: the Inspector's detail panel does it, and compares the shown
  entity's fields, after an edit and else twice a second, not in every frame.
- **What widgets give the entities of instances** (`internal/given_by_widget.hpp`). Set-up is
  the one moment a widget adds components to the entity it is on. For an entity of an instance
  (the templates name `InstanceOf` in a singleton, the widgets do not know them) the component
  ids are compared before and after it, and the new ones kept with a copy of their value in
  `GivenByWidgets` on the entity. `changesOf` leaves out what still has that value. Fields a
  widget goes on writing (a pane's share, the `Hidden` of tab pages) are noted as such where it
  writes them, when they change. Cost: a component check per widget made (a text field without a box of its own:
  one component more, once there are templates); nothing per frame.
- **Apply to template** (`applyChange`, `ecs/src/template_apply.cpp`). A change of
  `changesOf` is made on the template entity its instance entity points at. Values are copied
  as they are (a `ScratchValue`, no JSON) and their references turned back: the walk that maps
  template entity -> instance entity for the sync, inverted (`Instance`); an entity without an
  entry stops the change (`applyProblem`), except one the template's own value refers to. An
  added entity is copied with `copyIntoTemplate` and put before the template entity of the next
  sibling that has one, then the originals get `InstanceOf` to the copies. The instances are
  synced before, so that nothing waits, and after, without the one it came from
  (`syncTemplatesExcept`), which is like the template already. Undo in the Inspector
  takes the template's entity back and syncs the same way: the template's old value reaches the
  others and the left-out instance keeps its own without a recorded override.
  A moved entity: the template's goes into the template's entity of its parent, before that of the
  next sibling that has not moved.
  Several changes: removals, added entities, moved ones, added components, fields, then again what
  failed while something succeeds (`applyInOrder`), since one may refer to what another adds.
  Cost: a snapshot of the template and a pass over the world's instances per change.
- **Template groups** (`template_groups.cpp`; `switchInstances` in `templates.cpp`). Every
  version is a template of its own (a prefab tree under `plum.templateGroups.<group>`, of the
  first of its groups; a list on it, `InTemplateGroups`, when there are several, so finding a
  group's version is a lookup by name in it and then in each other group). Marks,
  no polling: enabling a group and `OnSet` of `Theme`/`Themes` mark that the enabled groups
  may differ; new, removed and nested templates mark that versions may. A marked sync sorts
  the enabled groups (priority, then name) and stops if they are the same as before
  and no template changed. Else each regular template with versions gets the first enabled
  group's version that does not contain itself (a depth-first search over names, following all
  versions of each), and the instances of all its other versions, found in one pass over the
  world's `InstanceOf`, change over. Per pair of versions: their entities are paired
  (`pairVersions`, the matching of the template update below, after entities that come from
  the same one of a common base); the old version's snapshot is rewritten with the new one's
  entities where paired and compared with the new one's snapshot. Per instance: `InstanceOf`
  is set to the paired entities and the difference is applied as in the sync, except that own
  values win over equal ones and keep their component. In an instance inside a template,
  entities that go are moved below a hidden prefab and remembered by template entity with that
  entity's snapshot (`ParkedParts`); when a version has the entity again, the snapshot joins
  the "before" side, so it is moved back and gets what changed meanwhile. What was added
  among such an instance's children stands before the inherited sibling that followed it,
  which the other version may lack: so the order is remembered (`KnownOrder`, by template
  entity and the children that had), and when the template's entity has these children again,
  or the most of them, additions go before what followed them then. What the instance had moved goes
  back to its own place in the same way: when a version lacks the entity or that parent, both are noted (`Displaced`),
  and the next version that has both puts them together again. Templates in which
  something changed over are synced with the same rules before the next one is looked at.
  Definitions are read (`writeTemplate`, copies) while the instances in templates are changed
  back to the regular versions (`RegularTemplates`): the same switch, restricted to prefabs,
  there and back. The snapshots from before are kept and put back wherever a template is not
  as it was, so the scene gets exactly the edits it had not got yet.
  Cost: two snapshots' comparison and one matching per pair of versions, and per instance its
  walk and the difference: for values as an edit, for structure the copying and deleting of
  entities (about 0.1 ms for 16).
- **Template update** (`updateTemplate`, `ecs/src/template_update.cpp`). The text is built as
  a template of its own under another name (so an error changes nothing; uses of the
  template being replaced are refused as cycles), then the existing tree is made equal to
  it. Pairing, new entity -> existing one, only between two plain entities or two instances
  of the same template: first named parts by their `part()` path anywhere in the tree, then
  top-down among the children of paired parents: a nested instance's entities by the
  template entity they come from, there first, then anywhere in the paired instance (moved ones); equal part names; equal contents (the subtree's
  components as text, without part names and references: finds renamed entities and unnamed
  ones that others were inserted before); at last unnamed ones in order. References are
  pointed at the paired entities; entities get their new parents, parents first (so an
  entity never lands below itself, also when parent and child change places); paired ones
  take the new values member by member (undescribed members stay), unpaired new entities
  move over as they are; unpaired existing ones are deleted (not event handlers); child
  order is set. The normal sync then compares the template's snapshots. Cost: O(entities x
  fields), plus O(children²) among unpaired siblings.
- **Following template files** (`plum/dev/src/template_files.cpp`, `file_watcher.cpp`). A
  thread (`FileWatcher`) compares the
  files' times and sizes every interval and reads a file once they stayed the same for one
  interval (not half written); contents go to the UI thread. There changed files, files
  that failed before, and files whose templates use a changed one (not those with unsaved
  changes) are taken in rounds until a round takes none, so any order works. "Unsaved" is a
  comparison of `writeTemplate`'s text with the one when the file was last read or saved.
  Contents equal to the last known ones are ignored, so a save is not taken as a change.
- **Parts** (`part`). Depth-first search for `Part{name}` below the instance, not entering
  nested instances (entities whose `InstanceOf` chain reaches a template root); a dotted
  path repeats the search from each found part.

- **Copies for templates** (`makeTemplateFrom`, `copyIntoTemplate`). An entity of a scene
  points with `InstanceOf` at the outermost template's node; that node, itself part of a
  nested instance there, points on at the nested template's. A copy taken out of its
  instance follows this chain to the first step whose instance root lies inside the copied
  subtree (`nestedNode`) and points there; entities without such a step are the new
  template's own. Cost: O(entities x depth).
- **Template preview** (`plum/dev/src/template_preview.cpp`, `standInFor`). An entity of a template
  has no layout, so the Inspector's render view shows an instance under an entity outside
  the scene, laid out with it (`UiSystem::setDevRoots`). Each template that a render view shows has
  one, shared by all views; those no view shows go at the end of the frame (`keepOnly`). The selection is mapped to it by
  `InstanceOf` and clicks back the same way. A handle drag computes from the preview's
  start values and writes to the template's entity (`HandleDrag::passOn`), field by field and
  only values whose JSON changed since the last write; the sync in `applyDevChanges` brings
  them to every instance in the same frame, the preview included, without recording an
  override. The fields' JSON from the start is what a canceled drag writes back and what the
  undo step holds; a value equal to the start's is written as that JSON, too.
- **Behaviors** (`behaviors.cpp`). Definitions (name, part names, a type-erased function) in
  the singleton `detail::BehaviorRegistry`; the contract's `PartRef` members are listed with
  a C++26 structured binding pack, so a contract is written once. An observer on `Behaviors`
  only marks its entity, and a new definition marks all. A template sync after which `part()`
  may find other entities (one added, removed, moved or reordered, or a changed `Part`) marks
  the entities with `Behaviors` in each instance it reached and around it
  (`checkBehaviorsAround`); one that only changed values marks none. `updateBehaviors` takes the marked entities, deepest first, and compares each one's
  names and freshly found parts (`behaviorPart`: the first alias for the name in
  `Behaviors::aliases`, a linear search, then `part()`) with those its behaviors ran with (`AttachedBehaviors`):
  equal ones stay, the rest are detached and run again, in rounds until nothing is marked
  (at most 16). To know what to detach, the subtree's entities and bindings are listed
  before a behavior runs and compared after: the topmost new entities (event handlers are
  entities in flecs) and the new bindings are its own; new `WidgetPart`s below an existing
  entity belong to that widget. Cost: two walks of the subtree per run, a `part()` search
  per contract part and marked entity, two checks per call when nothing is marked.

## Undo

`plum/core/include/plum/core/undo.hpp`, `plum/ecs/src/undo.cpp`

- **Steps** live in a deque with a position: steps before it can be undone, after it
  redone; a new step erases those after the position. The limit drops from the front
  (O(1) per step). A step is a label and a list of commands; undo runs them backwards.
  A step is applied whole or not at all: when a command throws, those before it are
  reverted. The deque does not change meanwhile: `clear` and `setLimit` from a command
  wait for the end of its step, `undo` and `redo` from one are refused.
- **Groups** collect pushes into one pending step while a depth counter is above zero;
  inner groups only count. The step is added when the outermost group ends, if not empty.
- **Merging** is explicit: a mergeable push asks the last command of the newest step
  (only when that step is at the position and still open) to `absorb` it; the command
  checks that it changes the same thing (same State cell; same entity, component and path)
  and takes the new end value, keeping its old start. Any other push, undo, redo,
  `markClean` or `endMerge` closes the step. `useUndoStack` closes it when a `UserAction`
  reaches the scope: `emitUserAction` emits it on the target and each ancestor (O(depth)),
  from pointer presses, non-repeat key presses outside text fields, screen-reader actions
  and the application's own input.
- **Clean mark:** the saved position as an index, adjusted when the limit drops steps and
  invalidated when the steps it pointed at are erased or a merge changes the step at it.
- **Reentrancy:** while commands run for undo or redo, pushes are ignored, so changes the
  commands cause (State setters, observers) are not recorded as new steps.
- **Field commands** keep both values as JSON from `readField` and write them back with
  `writeField`, so they work for any described component and apply the same rules.

## Inspector

`plum/dev/src/entity_tree.cpp`, `plum/dev/src/detail_panel.cpp`, `plum/dev/src/field_editors.cpp`,
`plum/dev/src/field_access.cpp`, `plum/dev/src/select_mode.cpp`,
`plum/dev/src/app_selection.cpp`, `plum/dev/src/view_interaction.cpp`,
`plum/dev/src/entities_panel.cpp`, `plum/dev/src/dev_mode.cpp`

- **Entity tree items** are rebuilt from the application's world after each application
  update: a depth-first walk from the roots (the main root, parentless `NativeWindow`s)
  that descends only into entities whose id is in the TreeView's expanded set (a hash
  set); a collapsed entity gets `hasChildren` from a scan of its children that stops
  doing work at the first listed one. Cost: O(listed rows + children of the listed
  collapsed entities), nothing for the hidden part of the world. `kindOf` finds a row's
  words and icon together. Hidden widget parts are
  replaced by their own listed children (recursively), so application entities inside a
  part move up; observers, systems and queries are skipped with their subtrees. The new
  list is compared with the TreeView's items, expanded and selected and written only when
  one differs, so the widget's own "nothing changed" check (see Tree view rows) keeps an
  idle tree free of entity work. A row, a column or a grid is labelled with the first text directly
  inside it, looked for among its first 8 children only, so that a long list costs no more than a
  short one. Keys are full entity ids (with generation): a recycled
  index is a new key.
- **Filter:** the walk descends everywhere, appends each entity, and truncates the list
  back to where it was when neither the entity's label nor anything below it matched
  (case-insensitive substring search). When the text changes, the expanded set becomes
  every listed item followed by a deeper one; the set from before the filter is kept and
  restored when it is cleared.
- The tree view makes rows only for the items in view (see Tree view virtualization), so
  a fully expanded world costs the item rebuild (about 0.4 µs per item) plus ~30 rows.
- **Selection** is an entity of the application's world. Its row is the nearest entity of
  its parent chain that the tree lists (walk from the root down, skipping hidden parts,
  stopping at an internal); selecting from code adds its whole parent chain to the
  expanded set. Of several, the current one is kept apart from the others (a vector, empty for one).
  The tree gets a selection only when the set of rows it should mark is another one than it has
  (hash set), so its own current row, which Ctrl+arrows move without selecting, stays.
  Commands go through them from the top of the tree down: the ancestors of all are collected in a
  hash set, then a walk from the roots enters only those and stops at a selected entity, which leaves
  out what is inside another one. O(selected x depth + children of their ancestors).
- **Back and forward** (`plum/dev/src/selection_trail.cpp`): a vector of the entities selected one
  after the other (at most 100) with a position. The selection is compared with the last one once
  per frame, whoever changed it; a new one cuts off what is ahead and is appended. Steps in a
  row made by arrow keys in a tree replace each other. Dead and set-aside entities are skipped
  when looking for a target, not removed, as undo may bring them back. A step holds all selected
  entities; a selection of several that shares one with the step before replaces it.
- **Where a template is used** (`plum/dev/src/template_uses.cpp`): looked up after an edit, else
  twice a second. Variants: depth first over `variantsOf`, then one pass over all `InstanceOf`
  with a hash map from template to count, instead of a pass for each. Templates that use it: a
  walk over the entities of all templates for those whose `InstanceOf` names its root; inherited
  ones name the entity in the base, so they drop out. Instances: a pass over `InstanceOf`.
  The lists are virtualized (see List view); an unchanged result wakes nothing.
- **Detail panel editors** are chosen from the field's flecs meta type, recursively: a
  primitive gets a checkbox (bool) or a number field (up to 32-bit integers and floats;
  64-bit ones would lose digits in a float and go to JSON), an enum a dropdown of its
  constants (children of the enum's entity with a `(Constant, value)` pair), an opaque type
  serialized as a string a text field, a struct a row of number fields when it has at most
  four numeric members, a color picker when it is a `vec4` marked as a color on the type it
  belongs to (`ColorMembers`, passed down as the owner while recursing into structs and
  optionals; a name like color or tint as fallback), otherwise
  its members as rows; an optional (`OptionalType` on its type) a checkbox and its value's
  editor; anything else a JSON text field. Each editor keeps a *field access* (component,
  dotted path, and for optionals a path inside the value): reading an optional's part
  parses the optional's JSON value into a scratch value of its type (`ecs_value_new`,
  `ecs_ptr_from_json`) and serializes the member found by a meta cursor; writing replaces
  that member in the scratch value and writes the whole optional back.
- **Fields without effect** (`plum/dev/src/field_overrides.cpp`): `overrideOf` repeats the rules by
  which drawing (`boxColor`, `borderColor`, `submitSubtree` in `scene.cpp`, `cornerRadiiOf`) and layout
  take something else than a field: `Themed`, `InteractiveColors`, `LayoutRect`, a container. Asked
  for every shown field in every frame, as a value of `Themed` changes without the archetype. A
  change of those rules changes it too.
- **Read-only rows** (computed components) take the same choice, but turn the field's JSON
  into text (numbers trimmed to two decimals, a small struct's members joined, enum and
  string quotes dropped, colors as hex beside a swatch); a world matrix is split into
  translation, rotation (atan2 of the first column) and scale (length of the first
  column; determinant / that for y) with `decomposeAffine2D`.
- **Refresh:** the sections are rebuilt when the selected entity or its archetype (its
  table pointer: any added or removed component) changes; otherwise each frame reads every
  shown field as JSON (O(fields of the selected entity)) and updates an editor only when
  the text differs from what it last showed; a text field with focus is skipped and
  offered again next frame. A write clears the remembered text, so a value the
  component did not take is shown again from the component.
- **Several entities in the detail panel:** the sections are rebuilt when the set of components all have
  changes; that set is computed again only when one of the archetypes did. The editors show the
  current entity's values as above. Whether the others have the same is looked at after an edit, else
  twice a second (one more frame is asked for, so an idle program ends with a comparison): per field
  up to the first entity that differs. Numbers, enums and vectors of them are compared as bytes at their offset in the
  component, found once per field with a meta cursor; only what differs there, and other types, are
  read as JSON. O(shown fields x selected entities) when all are the same. An edit writes one command
  with every entity's values before and after (`SeveralChange`), which takes in the next one of the
  same field and entities: steps of an undo group would not merge.
- **Select mode picking** is the scene pick (see "Picking") with another filter: every
  entity with a `visualArea` is a candidate, and no modal floor; so draw order, stacking
  contexts, scroll clips and the inverse world transform (the entity's own coordinates,
  rounded corners included) are the same as for clicks. O(scene entities under the
  window) per hover frame and per click. The dev hook takes the pointer of every
  application window before its scene sees it (`beforeUpdate` for the main window,
  `windowPointer` for native ones), remembering per window whether the button was down,
  so presses are found with `buttonTransitions` as the scene finds them. Stepping up: the
  last click's point and window are kept; a click within 4 px in the same window, while the
  selection is the hit entity or one of its ancestors, selects the selection's parent.
- **The hover overlay** is a small scene in the Inspector's world that no `UiSystem`
  draws: its frame takes the target's world matrix decomposed into translation, rotation
  and scale (x scale = length of the first column, y = determinant / x scale, so a
  mirror stays; a skew is lost), with the target's visual area as a tinted box and a
  border of 1.5 / sqrt(|det|) pixels so the line stays thin at any scale. The label is laid
  out on its own (`updateLayout`) and placed above the area's upright bounds (below when
  there is no room), clamped into the window. After the application's draw the overlay is
  submitted into the surface of the window under the pointer (`beginSurface` again adds
  to that surface's list), then the main surface is begun again.
- **Selection handles** (`plum/dev/src/handles.cpp`): a second overlay scene like the hover
  outline (same decomposed frame and border), plus handles placed directly in window
  coordinates (the target's world matrix applied to the corners and edge middles of the
  *handle area*: the target's area, each side widened about its center to at least 44 px on
  screen, i.e. to 44 / |W's column| in own coordinates; the outline is the area itself),
  turned with the target but never scaled, so they keep their size on screen; the rotate
  handle sits 24 px beyond the top edge along the drawn "up" (the direction from the
  bottom edge's middle to the top edge's). Hit tests map the pointer into each handle's
  own coordinates (inverse of its world transform, a 14 px square), rotate first, then
  corners, then edge middles, then the move area (the target's area in its own
  coordinates). Of the corners within reach the nearest one, then of the edge middles.
  A target with a side under 20 px on screen has no presses on its pivot: they move it. A press found by `buttonTransitions` on a handle starts a drag before the
  select-mode pick sees it. A drag keeps the target's `Transform2D`, world matrix W, and
  parent matrix P = W x inverse(local) from its start:
  - move: position += P^-1(pointer) - P^-1(start), after a 3 px threshold;
  - turn: the pointer's angle about the pivot c (own coordinates; at the start it is at
    C = pos0 + R0(S0 c) in the parent) in the parent's coordinates, accumulated from wrapped
    increments (`remainder(a - last, 2 pi)`) so turns past 180 degrees do not jump; Shift
    rounds the result to 15 degrees; a free target's position becomes C - R(S0 c), so the
    pivot stays (a laid-out one's pivot is its origin, c = 0);
  - pivot: the pointer mapped by W^-1, or the nearest of the eight handles and the center
    when one is within 6 px on screen; kept by the overlay per selected entity;
  - scale: q = W^-1(pointer) - b in the start's own coordinates, b from the area's corner or
    edge to the handle (0 unless the handle area is wider; a proportional resize does the same); per axis the handle moves
    factor = (q - A) / (H - A) of its span from the opposite handle A (Shift: the
    projection of q - A on H - A for corners), clamped to at least 0.01; a free target's
    position is then set so that A maps to the same parent point:
    position = (pos0 + R(S0 A)) - R(S A);
  - resize: the `LayoutRect` grows by the pointer's travel in own coordinates along the
    handle's axes whose `LayoutItem` rule is fixed or percent (rounded, at least 0; with
    Shift and both axes sized, one factor for both: the projection of q - A on H - A in
    rect coordinates, an edge's own axis ratio); the
    rule keeps its kind: fixed takes the new size, percent value x new / old size (exact
    while the rule alone decides the size). On an image's fit axes `ImageVisual::size` takes
    the new size (at least 1), unless its container stretches it beyond that size; on its
    axes with a rule the image's size is lowered to the new one where it is above it, as
    layout takes it for the minimum. Other fit and grow axes are skipped. An image without a
    `LayoutRect` is resized the same way. Same anchor rule for free targets (anchor as a
    fraction of the old and new size, less the image's pivot without a `LayoutRect`).
  Writes go through `writeField` each frame (the engine's rules: modified, layout dirty);
  at the release the JSON of `Transform2D` (`LayoutItem`, `ImageVisual::size`) from the start and now
  become one undo step of `FieldChange`s in a group.
- **Handles of several entities** (`SelectionOverlay::showGroup`, `HandleDrag::updateGroup`): the frame is the
  union of the members' upright bounds in the pixels the overlay is drawn in, C its center; an outline
  per member (entities kept for the next group). A drag has one change G in those pixels for all: a
  translation, a rotation about C (the pointer's angle accumulated as for one entity) or a scale about C
  by dot(p - C, s - C) / |s - C|^2 (s: the press). With P a member's parent matrix, its free position
  becomes P^-1 G P(pos0); its rotation grows by the angle its x axis turns by under P^-1 G P, plus the whole
  rounds the pointer went, which is right in turned, scaled and mirrored parents (in one scaled
  unevenly no rotation is exact: `Transform2D` has no skew); its scale is multiplied. During the
  drag the frame is the one from the start with G applied, as the union around turning entities would
  breathe. Members inside another moving member are left out (hash set of ids, walk up the parents),
  for a move after those a layout places. O(members) per pointer move, and per frame while several
  are selected.
- **Handles in the render view:** the same overlay and drag, shown through the view's fit V
  (application window pixels to the Inspector's): the overlay's matrix is V x W, so its
  handles and hit tests are in the Inspector's pixels with their usual size, and a drag
  starts from W' = V x W and P' = W' x inverse(local); every formula above then holds in
  those pixels (thresholds and snapping on screen), and what is written is still the
  target's own fields. V must not change during a drag: the view keeps its fit from the
  press to the release (`RenderView::freeze`). A click maps the point by V^-1 and picks
  with the select mode's `ClickPicker` from the view's root (same place again: the
  parent), a result outside the root's subtree (stepped past it) becoming the root; a
  press on a handle other than the rotate handle released within 3 px of where it went
  down is a click too. The view's panel tracks the pointer
  (`TracksPointer`; `PointerHeld` carries the modifiers), so presses there are the
  Inspector's like any widget's; the drags' writes happen in the Inspector's update and are
  laid out by `applyDevChanges` (below) before the frame is drawn.
- **Render view fit, zoom and pan** (`render_view.cpp`). The fit: zoom z = min(room /
  drawn size, 4), offset centring the drawn bounds, rounded to physical pixels. It is kept
  (no new fit) while the new one would move the bounds' two corners by at most 2 px and the
  root and panel area are the same, so a caret or a changing digit does not make the view
  wobble by a pixel every frame. Wheel steps n over the panel: pan by 48 n px, or with
  Ctrl / the primary modifier zoom by 1.25^n about the pointer a: V' = T(a) S(k) T(-a) V,
  k clamped so the zoom stays within 1/32..64. A view set by hand is stored relative to
  the panel's top-left (T(-panel) V') and applied as T(panel) H each frame, so it moves
  with the panel (an in-page Inspector dragged, a taller window); Fit or a new root drops
  it. The hover outline in the view picks with `pickVisual` from the root at V^-1 p, except
  over a handle of the selection (other than the inside area), while the panel is pressed
  or during a drag; its label is kept inside the panel.
- **Asset browser** (`asset_browser.cpp`). The tree holds the entries of the root and of
  the expanded folders only, read with one `directory_iterator` per folder: at once after an
  expansion or selection, else when a frame comes at least 1 s after the last look (no
  thread, no frames asked for). Each path keeps the number it got when first seen as its
  tree key, so rows survive changes around them; `TreeView` is written only when the list
  differs. `name@2x.png` beside `name.png` has no row. The selected file's time and size (and
  its `@2x` file's) are compared at each look; a difference drops
  the preview's handles and loads again. An image is scaled by min(room / size, 16) after the
  Inspector's layout and placed `Floating`, so it never holds the pane open; its checkered
  squares are submitted after the scene with a z between the pane's box and the image. A
  font's sample is the first of a list of pangrams whose characters it all has (`hasGlyph`,
  fallbacks not counted).
- **Edits after the update:** the Inspector's world is updated after the application's,
  so its edits come after the application's layout. Each write (and each undo or redo of
  an Inspector step, wrapped in a counting command) increments a counter; when it moved,
  `UiSystem::applyDevChanges` lays out and places widgets again before the frame is drawn.

- **Theme panel** (`theme_panel.cpp`): each frame compares the shown `Theme` and the list of
  names with what the panel last showed (nothing while its tab is in the background) and
  writes only editors whose value differs. Which named theme is shown is found by value
  (`currentTheme`, `plum/ecs/src/themes.cpp`): the one last used, else a linear search.
  A list change is undone with copies of the whole list, a value with the value alone, set
  in the theme of that name.

## Assets and services

`plum/assets/src/`, composition roots in `sandbox/main.cpp`, `bench/ui_bench.cpp`

- **Reference-counted handles** (`ImageHandle`, `FontHandle`, both `shared_ptr` based): the
  last copy releases the GPU resource. Caches map normalized paths to handles; missing
  images share one placeholder. GPU releases wait until after the frame that may use them.
  Both caches keep theirs in a `LiveEntries` (`live_entries.hpp`): a map by file, and a second
  one that leads from paths as they were asked for to the live entry, so a repeated load neither normalizes its path nor looks for it on the disk
  (`assetFile()` has to, once the program links a library with assets). Its paths go with
  their entry, and all of them at a `reload()`, as files may have come or gone.
- **Hot reload** (`IImageCache::reload`, `IFontCache::reload`, `plum/dev/src/asset_files.cpp`).
  A `FileWatcher` posts the names of changed files, and of those that stayed away for two
  looks, to the UI thread. An image is decoded and uploaded as a new image first; then the
  entry takes its id and removes the old one. A font builds its new outline data, with every
  code point it had, beside the old and swaps it in within the same `SlugFont` (fallback chains
  and text fields point at it), and is registered again under a new `FontId`; so are the fonts
  that have it as a fallback, after dropping their shaped runs. The new ids are what makes
  everything else follow: footprints of partial redraws contain the material and the image, and
  the layout's record of what it read contains the font's id. No pixels are changed under an
  old id, so textures stay immutable and nothing asks for a content version. Image sizes in
  components are compared with the handle's before and after. Cost: nothing without a watcher.
- **Images in the background** (`plum/assets/src/image_loader.cpp`). One worker with a queue of jobs
  under a mutex; it reads, decodes, makes the mipmaps and, for linear blending, converts. `load()` takes
  the size from the file's header (bimg's `imageParseInfo` on the first 64 KB, else on the whole file).
  A job points back to its entry and variant, which only the UI thread follows; an entry that goes
  clears that pointer and marks the job, so the worker skips it or its result is dropped. `uploadLoaded()`
  hands finished jobs to the renderer in their order: one, and more while they fit into 16 MB. The worker
  pauses while 128 MB of finished pixels wait (no window is visible, so nobody takes them). While
  anything is on its way `UiSystem` asks for 60 frames a second, as for an animation; the worker wakes
  nobody. A failure starts the other file of a pair, else the entry shows the placeholder and
  leaves the cache's maps, so that the next `load()` tries again.
- **Images of two resolutions** (`ImageEntry`): a handle holds up to two files, `name.png` and
  `name@2x.png`, each none, waiting, loaded or failed. `ImageHandle::id(contentScale)` picks
  the second above a scale of 1, starts loading it if it is waiting and gives the other one meanwhile, or when it fails;
  the scene asks with the scale of the window being drawn. Loading a handle reads one of them
  (for the renderer's scale at that moment) and, when both exist, the ordinary one's
  header, which gives the logical size.
- **Dependency injection** with Fruit: services form a graph checked at compile time;
  per-entity data lives in flecs, never in services.
- **File dialogs** (`platform/src/file_dialogs.cpp`, `file_dialog_<system>.cpp`). At most one open
  dialog, shared with the functions posted for it through weak pointers: a result counts only
  while its dialog is still the open one, so one that comes after `cancel()`, twice, or after the
  end of the service does nothing. Answers come from any thread and are posted to the UI thread.
  Linux tries the portal, then `kdialog` and `zenity`, on a thread per dialog that waits on the
  bus's socket (or the program's output) and a pipe whose closing ends it.

## Settings kept between runs

`plum/settings/src/settings_store.cpp`; design in `docs/design/persistence.md`

- **Store.** A sorted map (`std::map` with a transparent comparator) of key to text; keys
  by prefix are a `lower_bound` scan. A dirty flag is set only when a value really changes,
  so code may write the same value every frame for free.
- **Persistent States.** The store keeps, per tracked State, its key, the State's last seen
  version and an encoder; `sync()` compares versions (no value comparisons) and encodes
  only what moved.
- **Batched writes.** `flushIfDue(now)` remembers when the store first became dirty and
  writes once the backend's delay has passed from then (later changes do not push the write
  back, so a long drag still saves every second); the remaining time goes to the frame
  demand so idle on-demand loops wake for it. After a failed write the store stays dirty and
  tries again every `kRetrySeconds` (10 s), not every frame.
- **Merged writes.** Several copies of a program share the file. The store keeps the set of keys
  set or removed since its last successful write; `ISettingsBackend::update` reads what is saved
  now, lets the store change those keys, and writes the result; all other keys stay as they
  are. Linear in the number of changed keys per write, besides reading and writing the text.
- **Lock.** `file_lock.hpp`: an exclusive lock (`flock`, `LockFileEx`) on `<file>.lock` around
  reading and writing, tried every 2 ms for at most 0.5 s; a busy lock counts as a failed write.
  A file of its own, since the settings file is replaced by a rename. Temporary files have the
  process ID and a counter in their names, for file systems without locks.
- **Unreadable is not empty.** A backend's `load()` tells "nothing saved" (no file) from
  "cannot be read"; the store then drops the backend and keeps values in memory only, since
  its next write would replace what is there.
- **Used keys.** A set of the keys read or set in this run (filled by `value`/`setValue`,
  not by listing); `flush` writes only those, so keys nothing asked for drop out.
- **Atomic file writes.** The whole text is written to `<file>.tmp` and renamed over the
  file (rename replaces atomically on POSIX file systems).
- **Text format.** One `key=value` line per entry, sorted; backslash escapes (`\\`, `\n`,
  `\r`, and `\=` in keys). Parsing splits at the first unescaped `=` and skips lines it
  cannot read. Typed values go through `SettingCodec<T>`: integers with
  `std::from_chars`, floating point through a classic-locale stream (Apple's older system
  libraries lack floating `from_chars`), vectors space-separated, string lists with each
  item terminated by `,` (so an empty list and a list of one empty item differ).

`plum/ecs/src/persistence.cpp` (view state, `Persist`)

- **Restore once, save always.** `restorePersisted` runs early in `UiSystem::update` (after
  the first bindings, before native windows are made and before layout) for `Persist`
  entities without the `PersistRestored` tag, then adds it; `savePersisted` at the end of
  the update writes every tagged entity's values (the store ignores unchanged ones). An
  entity is never saved before it was restored, so its starting state cannot overwrite
  the saved one.
- **Expanded and chosen items** (`widgets/widgets_persistence.cpp`). Per entity a copy of the keys last
  saved (`KeptItems`); an update compares it with the widget's (O(keys), no allocation) and writes
  only a change. More than 256 expanded keys are put into a hash set against the items: those
  that are items stay, of the others the last 256.
- **What an entity keeps** is chosen by its components: `NativeWindow` (position, size),
  else a position when layout does not place it (no `LayoutContainer` parent, or
  `Floating`; not a resize grip), plus `ScrollContainer`, `Tabs`, `TextField` (not
  password fields) and `ResizeHandle` values.
- **Pending scroll offsets.** A saved offset becomes `PendingScroll{offset, shown}`.
  `applyPendingScrolls` runs right after the first layout of the update: if the
  container's destination moved away from `shown`, someone scrolled first and the saved
  value is dropped; if `maxOffset()` (content − viewport, from that layout) reaches the
  saved offset, it is applied without smoothing, the root is marked dirty and layout runs
  again in the same update. The first update that sees it records its `seconds`; after
  `kScrollWaitSeconds` without enough content the offset is applied clamped to
  `maxOffset()` (a frame is requested for that moment). While pending, the container's
  offset is not saved.
- **Closed tabs** (`Tabs::rememberClosed`, `DockSpace::rememberClosed`). `closeTab` appends the
  tab's key to `ClosedTabs` on its home (`tabsHome`: along `TabsOrigin`, then up to a
  `DockSpace`). Saving first drops the keys that a tab of that home has again. Restoring
  removes the first tab with each key: in a `Tabs` after its windows were torn off again (so
  a bar can end up empty), in a dock before its layout, which would place the unknown tab. A
  key this bar does not have is looked for in the group's other bars, as moved tabs are.
- **Tab order by label.** The saved label list is matched greedily against the current
  labels (each matched once, in saved order); unmatched current tabs follow in their own
  order. The result is a permutation `order[new] = old`, applied to labels and pages
  (`detail::reorderTabs`, the same page moves as dragging a tab). The selection is saved
  as a label and looked up after reordering.
- **Native window position, both ways.** `NativeWindowHost::applyChanges` keeps the last applied
  position per window: a component value that differs is applied to the OS window; else
  the OS window's position, when it moved more than a quarter pixel, is written to the
  component (in-canvas windows: their `Transform2D` converted with `toScreen`; their size likewise, between
  `NativeWindow::size` and the `LayoutItem` their grip sets).
- **Torn-off tabs.** Saving finds every `Tabs` whose `TabsOrigin` chain ends at the
  persisted bar and that sits in a `DetachedTabsWindow`, grouped by window; the wanted
  `key/detached/...` values are compared with the stored keys under that prefix (stale
  ones removed, the rest set, so an unchanged arrangement writes nothing). Restoring runs
  after the bar's order: per saved window, the first label still in the bar is torn off
  with `detachTab`, the others follow with `moveTab`, then the window's position, size and
  selection are set before its OS window is made.
- **Tabs moved between bars.** Before the order is applied, each label of the saved order
  missing from the bar is looked up in the other detachable bars of the same group (not
  torn-off ones); one whose own saved order does not list it gives it up through
  `moveTab`. Bars restore in any order: the bar restored first takes its tabs from the
  other one, whose saved order then simply no longer finds them.
