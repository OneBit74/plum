// SPDX-License-Identifier: MPL-2.0
// The body of fs_box.sc and fs_box_linear.sc. Only the latter converts gradients (marked by
// v_texcoord3.w): even an untaken branch costs time over a 4K canvas.

// Rounded boxes with an optional border, antialiased from the signed distance to the
// shape. Keep in step with roundedBoxDistance() in render/box.hpp.

#include <bgfx_shader.sh>

#if BGFX_SHADER_LANGUAGE_ESSL
// shaderc defaults ESSL fragment shaders to mediump; positions in large boxes need more.
precision highp float;
#endif

#include "clip.sh"
#if PLUM_LINEAR_BLENDING
#include "color.sh"
#endif

// roundedBoxDistance() comes from clip.sh.

// Coverage of a blurred edge (see blurredCoverage() in render/box.hpp): a Gaussian of
// standard deviation blur / 2 across the edge, with the same erf approximation.
float blurredCoverage(float d, float blur)
{
	float x = d / (blur * 0.5 * 1.41421356);
	float x2 = x * x;
	float e = sqrt(1.0 - exp(-x2 * (1.27323954 + 0.147 * x2) / (1.0 + 0.147 * x2)));
	return 0.5 - 0.5 * (x < 0.0 ? -e : e);
}

// Vertex colors arrive premultiplied, so blending is ONE, INV_SRC_ALPHA.
void main()
{
	vec2 p = v_texcoord0;
	vec2 halfSize = v_texcoord2.xy;
	float border = v_texcoord2.z;
	// Box units per window pixel, from the area a pixel covers (rotation invariant).
	vec2 dx = dFdx(p);
	vec2 dy = dFdy(p);
	float unitsPerPixel = max(sqrt(abs(dx.x * dy.y - dx.y * dy.x)), 1e-6);

	float clip = clipCoverage(v_texcoord3);
	float distance = roundedBoxDistance(p, halfSize, v_texcoord1);
	vec4 fill = v_color0;
	vec4 borderColor = v_color1;
#if PLUM_LINEAR_BLENDING
	if (v_texcoord3.w > 0.5) {
		fill = premultipliedToLight(fill);
		borderColor = premultipliedToLight(borderColor);
	}
#endif
	float blur = v_texcoord2.w;
	if (blur > 0.0) {
		// At least one pixel of blur, so a tiny blur does not alias.
		gl_FragColor = fill * (blurredCoverage(distance, max(blur, unitsPerPixel)) * clip);
		return;
	}
	float outer = clamp(0.5 - distance / unitsPerPixel, 0.0, 1.0);
	vec4 color = fill;
	if (border > 0.0) {
		vec4 innerRadii = max(v_texcoord1 - border, vec4(0.0, 0.0, 0.0, 0.0));
		float inner = clamp(0.5 - roundedBoxDistance(p, halfSize - border, innerRadii) / unitsPerPixel, 0.0, 1.0);
		color = mix(borderColor, fill, inner);
	}
	gl_FragColor = color * (outer * clip);
}
