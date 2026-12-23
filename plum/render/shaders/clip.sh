// SPDX-License-Identifier: MPL-2.0
// Per-pixel clipping shared by the box, text and image shaders. Every vertex carries the
// row of its clip in the clip table (see kClipTexels in render/draw_list.hpp); the shader
// follows the chain of parents, so nested, rotated and rounded clips are exact at every
// level, and quads with different clips share a draw call. Keep roundedBoxDistance() in
// step with render/box.hpp.

#if BGFX_SHADER_LANGUAGE_ESSL
// The table holds window coordinates: the sampler needs full precision.
precision highp sampler2D;
#endif

SAMPLER2D(s_clips, 3);  // RGBA32F, 5 texels per row (one clip), row 0 = no clip

// Must match kMaxClipDepth in render/draw_list.hpp.
#define kMaxClipDepth 8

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

// How much of the pixel the clip chain keeps (0..1). `positionAndClip` = (window position,
// clip row, free for the shader). Each level: its rect, then its shape if it has one, each
// antialiased over one pixel (pixel-aligned edges stay hard).
float clipCoverage(vec4 positionAndClip)
{
	vec2 p = positionAndClip.xy;
	// Derivatives first: they must not sit in non-uniform control flow.
	float pixel = clipUnitsPerPixel(p);
	float coverage = 1.0;
	int row = int(positionAndClip.z + 0.5);
	for (int depth = 0; depth < kMaxClipDepth; ++depth) {
		if (row <= 0) {
			break;
		}
		vec4 rect = texelFetch(s_clips, ivec2(0, row), 0);
		vec4 map0 = texelFetch(s_clips, ivec2(1, row), 0);  // xyz: shape x from (x, y, 1); w: parent
		vec4 map1 = texelFetch(s_clips, ivec2(2, row), 0);  // xyz: shape y; w: 1 with a shape
		vec2 outside = max(rect.xy - p, p - rect.zw);
		coverage *= clamp(0.5 - max(outside.x, outside.y) / pixel, 0.0, 1.0);
		if (map1.w > 0.5) {
			vec2 halfSize = texelFetch(s_clips, ivec2(3, row), 0).xy;
			vec4 radii = texelFetch(s_clips, ivec2(4, row), 0);
			vec2 local = vec2(dot(map0.xyz, vec3(p, 1.0)), dot(map1.xyz, vec3(p, 1.0)));
			// Shape units per window unit, from the map (affine: the same everywhere).
			float scale = sqrt(abs(map0.x * map1.y - map0.y * map1.x));
			float d = roundedBoxDistance(local, halfSize, radii);
			coverage *= clamp(0.5 - d / max(pixel * scale, 1e-6), 0.0, 1.0);
		}
		row = int(map0.w + 0.5);
	}
	return coverage;
}
