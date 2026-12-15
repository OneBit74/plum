$input v_color0, v_color1, v_texcoord0, v_texcoord1, v_texcoord2

// Rounded boxes with an optional border, antialiased from the signed distance to the
// shape. Keep in step with roundedBoxDistance() in render/box.hpp.

#include <bgfx_shader.sh>

#if BGFX_SHADER_LANGUAGE_ESSL
// shaderc defaults ESSL fragment shaders to mediump; positions in large boxes need more.
precision highp float;
#endif

float roundedBoxDistance(vec2 p, vec2 halfSize, vec4 radii)
{
	vec2 side = p.x > 0.0 ? radii.yz : radii.xw;  // (top, bottom) radius on p's side
	float r = p.y > 0.0 ? side.y : side.x;
	vec2 q = abs(p) - halfSize + r;
	return min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0, 0.0))) - r;
}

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

	float distance = roundedBoxDistance(p, halfSize, v_texcoord1);
	float blur = v_texcoord2.w;
	if (blur > 0.0) {
		// At least one pixel of blur, so a tiny blur does not alias.
		gl_FragColor = v_color0 * blurredCoverage(distance, max(blur, unitsPerPixel));
		return;
	}
	float outer = clamp(0.5 - distance / unitsPerPixel, 0.0, 1.0);
	vec4 color = v_color0;
	if (border > 0.0) {
		vec4 innerRadii = max(v_texcoord1 - border, vec4(0.0, 0.0, 0.0, 0.0));
		float inner = clamp(0.5 - roundedBoxDistance(p, halfSize - border, innerRadii) / unitsPerPixel, 0.0, 1.0);
		color = mix(v_color1, v_color0, inner);
	}
	gl_FragColor = color * outer;
}
