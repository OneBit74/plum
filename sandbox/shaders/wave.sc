// SPDX-License-Identifier: MIT-0
// Water in the element, over its color. p0: how full it is (0 to 1), the height of the waves in
// pixels; p1: the water's color.
#define MATERIAL_USES_TIME

vec4 material(Element element)
{
	float swell = sin(element.position.x * 0.12 + element.time * 3.14159265)
	            + 0.5 * sin(element.position.x * 0.07 - element.time * 1.57079633);
	float surface = element.size.y * (1.0 - element.p0.x) + swell * element.p0.y;
	// As soft an edge as the engine's own: one physical pixel.
	float water = clamp((element.position.y - surface) / element.pixel + 0.5, 0.0, 1.0);
	vec4 deep = vec4(element.p1.rgb * (1.0 - 0.4 * element.uv.y), element.p1.a);
	return mix(element.color, deep, water);
}
