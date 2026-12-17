# Paths: curves, B-splines, strokes, fills and chains

Owner's request (2026-12-17): the renderer draws objects harder than boxes: curves such as
B-splines, and graphical chains along a path. The owner chose (2026-12-17):

- chains: both separate links placed along a path and a texture bent along it;
- strokes: caps and joins, dashes, width and color varying along the path, and filled
  closed paths;
- an ECS component in the same change (not the renderer only).

## Design

- **Geometry on the CPU** (`render/path.hpp`): `Path` (lines, quadratic and cubic Beziers,
  B-splines converted exactly to Beziers, closed subpaths), flattened to quadratic pieces
  that turn by at most 45°, with arc lengths. The same pieces serve strokes, fills and
  placing things along a path.
- **Strokes stay quads.** Every primitive is a quad today; sorting, batching, clip chains,
  footprints and partial redraws are built on that. A stroke piece is a quad whose
  fragment shader measures the distance to its quadratic (closed form), like the box
  shader measures the distance to a rounded rectangle. Rejected: CPU triangulation
  (nanovg style; a new primitive kind and weaker antialiasing) and offsetting the stroke
  into an outline to fill (much more work for the same picture).
- **Each pixel once.** Neighbouring pieces overlap; a hard cut along the bisector at each
  joint gives every pixel to one piece, so translucent strokes stay even. Joins come from
  the shape of the two ends (round: point distance; miter: distance from the end's tangent
  line; bevel and miter limit: an extra antialiased half plane). Self-intersections of a
  path still blend twice (no stencil or offscreen layer).
- **Fills reuse Slug.** A closed path is a glyph outline: quadratic contours with nonzero
  winding. Fills build Slug curve and band data for the path and draw it with the text
  pipeline.
- **Chains.** Links: sample the path at equal arc-length steps and draw an image or box
  turned to the tangent. Bent texture: a strip of image quads (trapezoids) along the path,
  split where the texture repeats.

## Stages

1. Path geometry and strokes (renderer, CPU reference, GPU test). Done.
2. Fills. Done.
3. Chains. Done.
4. ECS component, guide recipe, sandbox demo. Done (`PathVisual`, `PathImageVisual`,
   `ChainVisual`; Gallery page "Paths").
