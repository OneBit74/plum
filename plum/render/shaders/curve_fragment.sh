// SPDX-License-Identifier: MPL-2.0
// The body of fs_curve.sc and fs_curve_linear.sc. Only the latter converts gradients (marked by
// v_texcoord3.w): even an untaken branch costs time over a 4K canvas.

// One piece of a stroke: a band around a quadratic Bezier, antialiased from the distance to
// the curve. Keep in step with tests/curve_reference.hpp (CPU port) and
// quadraticDistance() in render/src/path.cpp. Inputs: see CurveVertex in
// render/draw_list.hpp.

#include <bgfx_shader.sh>

#if BGFX_SHADER_LANGUAGE_ESSL
// shaderc defaults ESSL fragment shaders to mediump; the cubic solve needs full precision.
precision highp float;
#endif

#include "clip.sh"
#if PLUM_LINEAR_BLENDING
#include "color.sh"
#endif

float cross2(vec2 a, vec2 b)
{
	return a.x * b.y - a.y * b.x;
}

vec2 safeNormalize(vec2 v, vec2 fallback)
{
	float l = length(v);
	return l > 1e-12 ? v / l : fallback;
}

// Distance from p to the quadratic (0, b1, c1) and the parameter of the nearest point:
// the nearest point solves a cubic (Inigo Quilez's closed form). The cubic loses its
// precision as the curve straightens (it divides by |b|^2), so gently bent curves take
// Newton steps from the nearest point of their chord, which is exact for straight ones.
vec2 curveDistance(vec2 p, vec2 b1, vec2 c1)
{
	vec2 a = b1;
	vec2 b = c1 - 2.0 * b1;
	vec2 d = -p;
	float chord2 = dot(c1, c1);
	float bb = dot(b, b);
	if (bb <= 0.03 * chord2 || bb < 1e-12) {
		if (chord2 <= 0.0) {
			return vec2(length(p), 0.0);
		}
		float t = clamp(dot(p, c1) / chord2, 0.0, 1.0);
		for (int i = 0; i < 3; ++i) {
			vec2 v = d + (2.0 * a + b * t) * t;
			vec2 speed = 2.0 * (a + b * t);
			float speed2 = dot(speed, speed);
			// Far on the inner side of the bend the slope can vanish: keep the steps bounded.
			float slope = max(speed2 + 2.0 * dot(v, b), 0.25 * speed2);
			t = clamp(t - dot(v, speed) / slope, 0.0, 1.0);
		}
		return vec2(length(d + (2.0 * a + b * t) * t), t);
	}
	vec2 c = a * 2.0;
	float kk = 1.0 / bb;
	float kx = kk * dot(a, b);
	float ky = kk * (2.0 * dot(a, a) + dot(d, b)) / 3.0;
	float kz = kk * dot(d, a);
	float pp = ky - kx * kx;
	float q = kx * (2.0 * kx * kx - 3.0 * ky) + kz;
	float h = q * q + 4.0 * pp * pp * pp;
	if (h >= 0.0) {
		float root = sqrt(h);
		vec2 x = (vec2(root, -root) - q) * 0.5;
		vec2 uv = sign(x) * pow(abs(x), vec2(1.0 / 3.0, 1.0 / 3.0));
		float t = clamp(uv.x + uv.y - kx, 0.0, 1.0);
		vec2 v = d + (c + b * t) * t;
		return vec2(length(v), t);
	}
	float z = sqrt(-pp);
	float angle = acos(clamp(q / (pp * z * 2.0), -1.0, 1.0)) / 3.0;
	float m = cos(angle);
	float n = sin(angle) * 1.732050808;
	float t1 = clamp((m + m) * z - kx, 0.0, 1.0);
	float t2 = clamp((-n - m) * z - kx, 0.0, 1.0);
	vec2 v1 = d + (c + b * t1) * t1;
	vec2 v2 = d + (c + b * t2) * t2;
	float d1 = dot(v1, v1);
	float d2 = dot(v2, v2);
	return d1 <= d2 ? vec2(sqrt(d1), t1) : vec2(sqrt(d2), t2);
}

// How much of a pixel (width `pixel`) centered at distance d covers the band [-w, w].
float bandCoverage(float d, float w, float pixel)
{
	float h = 0.5 * pixel;
	return clamp((min(w, d + h) - max(-w, d - h)) / pixel, 0.0, 1.0);
}

// Half plane "dot(p, xy) <= z": w 1 is a hard split (by pixel center), 2 antialiased.
float halfPlaneCoverage(vec4 plane, vec2 p, float pixel)
{
	float outside = dot(p, plane.xy) - plane.z;
	if (plane.w > 1.5) {
		return clamp(0.5 - outside / pixel, 0.0, 1.0);
	}
	if (plane.w > 0.5) {
		return outside > 0.0 ? 0.0 : 1.0;
	}
	return 1.0;
}

// Signed distance from x to the interval [lo, hi] (negative inside).
float intervalDistance(float x, float lo, float hi)
{
	return max(lo - x, x - hi);
}

void main()
{
	vec2 p = v_texcoord0;
	// Derivatives first: they must not sit in non-uniform control flow.
	float pixel = clipUnitsPerPixel(p);
	float clip = clipCoverage(v_texcoord3);

	vec2 b1 = v_texcoord1.xy;
	vec2 c1 = v_texcoord1.zw;
	vec2 found = curveDistance(p, b1, c1);
	float d = found.x;
	float t = found.y;

	// Past a squared-off end, distance is measured from the end's tangent line.
	float endMode = floor(v_texcoord2.z * 0.5 + 0.25);
	float startMode = v_texcoord2.z - 2.0 * endMode;
	vec2 t0 = safeNormalize(b1, safeNormalize(c1, vec2(1.0, 0.0)));
	vec2 t1 = safeNormalize(c1 - b1, safeNormalize(c1, vec2(1.0, 0.0)));
	float along = 0.0;  // how far past an end along its tangent (negative before the start)
	float behind = -dot(p, t0);
	if (t <= 0.0 && behind > 0.0) {
		along = -behind;
		if (startMode > 0.5) {
			d = abs(cross2(p, t0));
		}
	}
	vec2 fromEnd = p - c1;
	float beyond = dot(fromEnd, t1);
	if (t >= 1.0 && beyond > 0.0) {
		along = beyond;
		if (endMode > 0.5) {
			d = abs(cross2(fromEnd, t1));
		}
	}
	float w = mix(v_texcoord2.x, v_texcoord2.y, t);
	float coverage = bandCoverage(d, w, pixel);

	vec4 dash = v_tangent;
	float period = dash.x + dash.y + dash.z + dash.w;
	if (period > 0.0) {
		// Arc length at t: the cubic Hermite through the ends' lengths and speeds.
		vec4 arc = v_normal;
		float tt = t * t;
		float ttt = tt * t;
		float s = arc.x + (ttt - 2.0 * tt + t) * arc.y + (3.0 * tt - 2.0 * ttt) * arc.w + (ttt - tt) * arc.z + along;
		float x = s - period * floor(s / period);
		float second = dash.x + dash.y;
		float outside = min(min(intervalDistance(x, 0.0, dash.x), intervalDistance(x, second, second + dash.z)),
		                    min(min(intervalDistance(x - period, 0.0, dash.x), intervalDistance(x - period, second, second + dash.z)),
		                        min(intervalDistance(x + period, 0.0, dash.x), intervalDistance(x + period, second, second + dash.z))));
		float cap = v_texcoord2.w;
		if (cap > 0.5 && cap < 1.5) {
			// Round dash ends: the distance to the dash's stretch of the center line.
			coverage = clamp(0.5 + (w - length(vec2(max(outside, 0.0), d))) / pixel, 0.0, 1.0);
		} else {
			coverage *= clamp(0.5 - (outside - (cap > 1.5 ? w : 0.0)) / pixel, 0.0, 1.0);
		}
	}
	coverage *= halfPlaneCoverage(v_texcoord4, p, pixel) * halfPlaneCoverage(v_texcoord5, p, pixel) *
	            halfPlaneCoverage(v_texcoord6, p, pixel) * halfPlaneCoverage(v_texcoord7, p, pixel);
	// Colors arrive premultiplied, so blending is ONE, INV_SRC_ALPHA.
	vec4 color = mix(v_color0, v_color1, t);
#if PLUM_LINEAR_BLENDING
	if (v_texcoord3.w > 0.5) {
		color = premultipliedToLight(color);
	}
#endif
	gl_FragColor = color * (coverage * clip);
}
