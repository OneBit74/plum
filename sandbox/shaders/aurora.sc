// SPDX-License-Identifier: MIT-0
// A gradient from p0 to p1 whose direction turns, once in 12 seconds. (12 divides the hour after
// which the time starts again, so there is no jump.)
#define MATERIAL_USES_TIME

vec4 material(Element element)
{
	float angle = element.time * 6.28318531 / 12.0;
	float along = dot(element.uv - 0.5, vec2(cos(angle), sin(angle)));
	return mix(element.p0, element.p1, smoothstep(-0.6, 0.6, along));
}
