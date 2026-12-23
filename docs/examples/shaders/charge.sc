// SPDX-License-Identifier: MIT-0
// A bar filled up to p0.x (0 to 1) with p1, over the element's color. p0.y: how bright the
// light is that runs along the filled part every two seconds.
#define MATERIAL_USES_TIME

vec4 material(Element element)
{
	float end = element.size.x * element.p0.x;
	float filled = clamp((end - element.position.x) / element.pixel + 0.5, 0.0, 1.0);
	float away = element.position.x / max(end, 1.0) - fract(element.time / 2.0) * 1.4 + 0.2;
	vec4 fill = element.p1;
	fill.rgb += element.p0.y * exp(-40.0 * away * away);
	return mix(element.color, fill, filled);
}
