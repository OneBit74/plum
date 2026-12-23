// SPDX-License-Identifier: MPL-2.0
// Position, size and distance to the outline, in units of p0.
vec4 material(Element element)
{
	return vec4(element.position / element.p0.xy, clamp(-element.distance / element.p0.z, 0.0, 1.0), 1.0)
	     * step(element.position.x, element.size.x);
}
