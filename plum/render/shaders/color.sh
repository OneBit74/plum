// SPDX-License-Identifier: MPL-2.0
// sRGB values and the light they stand for: srgbToLinear() and linearToSrgb() of
// render/color_blending.hpp.

// x: 1 when colors are blended as light (ColorBlending::Linear), else 0. Vertex colors are
// then light times alpha, kept as sRGB values, and the targets are in an sRGB format.
uniform vec4 u_linear;

vec3 toLight(vec3 c)
{
	vec3 dark = c / 12.92;
	vec3 bright = pow((max(c, vec3_splat(0.0)) + 0.055) / 1.055, vec3_splat(2.4));
	return mix(bright, dark, vec3(lessThanEqual(c, vec3_splat(0.04045))));
}

vec3 toSrgb(vec3 light)
{
	vec3 dark = light * 12.92;
	vec3 bright = 1.055 * pow(max(light, vec3_splat(0.0)), vec3_splat(1.0 / 2.4)) - 0.055;
	return mix(bright, dark, vec3(lessThanEqual(light, vec3_splat(0.0031308))));
}

// A vertex color as what is blended.
vec4 blendedColor(vec4 color)
{
	return u_linear.x > 0.5 ? vec4(toLight(color.rgb), color.a) : color;
}

// Between sRGB values times alpha and light times alpha.
vec4 premultipliedToLight(vec4 color)
{
	return color.a > 0.0 ? vec4(toLight(color.rgb / color.a) * color.a, color.a) : color;
}

vec4 premultipliedToSrgb(vec4 color)
{
	return color.a > 0.0 ? vec4(toSrgb(color.rgb / color.a) * color.a, color.a) : color;
}
