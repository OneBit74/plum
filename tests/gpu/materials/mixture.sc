// SPDX-License-Identifier: MPL-2.0
// p0 on the left, p1 on the right, stronger blue downwards by p2.x, and p3 added.
vec4 material(Element element)
{
	vec4 color = mix(element.p0, element.p1, element.uv.x);
	color.b += element.uv.y * element.p2.x;
	return color + element.p3;
}
