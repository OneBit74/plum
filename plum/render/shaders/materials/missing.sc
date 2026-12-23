// SPDX-License-Identifier: MPL-2.0
// Shown where a material is missing: magenta and black squares of 4 pixels, as for missing images.

vec4 material(Element element)
{
	vec2 square = floor(element.position / 4.0);
	float odd = mod(square.x + square.y, 2.0);
	return vec4(1.0 - odd, 0.0, 1.0 - odd, 1.0);
}
