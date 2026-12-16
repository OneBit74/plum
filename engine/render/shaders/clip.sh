// Per-pixel clipping shared by the box, text and image shaders. Every vertex carries its
// clip (see VertexClip in render/draw_list.hpp), so quads with different clips share a
// draw call. Keep roundedBoxDistance() in step with render/box.hpp.

// The vertex shaders pass: v_texcoord3 = (position in the clip shape's coordinates,
// window position), v_texcoord4 = clip rect (min, max), v_texcoord5 = (shape half size,
// -, -; half size < 0: no shape), v_texcoord6 = shape corner radii.

float roundedBoxDistance(vec2 p, vec2 halfSize, vec4 radii)
{
	vec2 side = p.x > 0.0 ? radii.yz : radii.xw;  // (top, bottom) radius on p's side
	float r = p.y > 0.0 ? side.y : side.x;
	vec2 q = abs(p) - halfSize + r;
	return min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0, 0.0))) - r;
}

// Units per window pixel of an interpolated position (rotation invariant).
float clipUnitsPerPixel(vec2 p)
{
	vec2 dx = dFdx(p);
	vec2 dy = dFdy(p);
	return max(sqrt(abs(dx.x * dy.y - dx.y * dy.x)), 1e-6);
}

// How much of the pixel the clip keeps (0..1): the window rect, then the shape, each
// antialiased over one pixel (pixel-aligned edges stay hard).
float clipCoverage(vec4 positions, vec4 rect, vec4 shape, vec4 radii)
{
	// Derivatives first: they must not sit in non-uniform control flow.
	float windowUnits = clipUnitsPerPixel(positions.zw);
	float shapeUnits = clipUnitsPerPixel(positions.xy);
	vec2 outside = max(rect.xy - positions.zw, positions.zw - rect.zw);
	float coverage = clamp(0.5 - max(outside.x, outside.y) / windowUnits, 0.0, 1.0);
	if (shape.x >= 0.0) {
		float d = roundedBoxDistance(positions.xy, shape.xy, radii);
		coverage *= clamp(0.5 - d / shapeUnits, 0.0, 1.0);
	}
	return coverage;
}
