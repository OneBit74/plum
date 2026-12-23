// SPDX-License-Identifier: MPL-2.0
// The rest of a material's shader (see material.sh): the outline, clips and blending.

void main()
{
	Element element;
	vec2 p = v_texcoord0;  // from the center
	vec2 halfSize = v_texcoord2.xy;
	element.size = halfSize * 2.0;
	element.position = p + halfSize;
	element.uv = element.position / max(element.size, vec2_splat(1e-6));
	element.pixel = clipUnitsPerPixel(p);
	element.distance = roundedBoxDistance(p, halfSize, v_texcoord1);
	element.coverage = clamp(0.5 - element.distance / element.pixel, 0.0, 1.0) * clipCoverage(v_texcoord3);
	element.color = v_color0;
	element.p0 = v_texcoord4;
	element.p1 = v_texcoord5;
	element.p2 = v_texcoord6;
	element.p3 = v_texcoord7;
	element.image = v_normal;
#if PLUM_MATERIAL_TIME
	element.time = v_texcoord2.z;
#endif

	vec4 color = clamp(material(element), 0.0, 1.0);
	vec3 rgb = u_linear.x > 0.5 ? toLight(color.rgb) : color.rgb;
	gl_FragColor = vec4(rgb * color.a, color.a) * element.coverage;
}
