// SPDX-License-Identifier: MIT-0
// The element's image seen through rings that run outwards from p0.xy (0 to 1 over the element);
// p0.z: how far they move it, as a share of its size.
#define MATERIAL_USES_TIME

vec4 material(Element element)
{
	vec2 from = element.uv - element.p0.xy;
	float away = length(from);
	float ring = sin(away * 40.0 - element.time * 6.28318531) * exp(-3.0 * away);
	vec2 moved = element.uv + from / max(away, 0.001) * ring * element.p0.z;
	vec4 color = elementImage(element, moved);
	return vec4(mix(color.rgb, vec3_splat(1.0), max(ring, 0.0) * element.p0.z * 4.0), color.a);
}
