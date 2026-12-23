// SPDX-License-Identifier: MPL-2.0
// What a material's shader is written with (guide, "Materials: shaders of your own").
// plum_add_shaders (cmake/PlumShaders.cmake) puts this before the program's file and
// material_main.sh after it; the file holds
//
//   vec4 material(Element element) { ... }
//
// All colors are sRGB values with straight alpha, whatever the renderer's ColorBlending.

#include <bgfx_shader.sh>

#if BGFX_SHADER_LANGUAGE_ESSL
// shaderc defaults ESSL fragment shaders to mediump: too coarse for positions and time.
precision highp float;
precision highp int;
#endif

#include "clip.sh"
#include "color.sh"

SAMPLER2D(s_image, 0);  // RGBA8, premultiplied alpha

// The element at the pixel being drawn. Lengths are in the element's own units (logical
// pixels, when it is not scaled).
struct Element
{
	vec2 position;   // from the element's top left corner, y down
	vec2 size;
	vec2 uv;         // position / size: 0 to 1 over the element
	float distance;  // to its rounded outline: negative inside
	float pixel;     // the length of a physical pixel, for edges as sharp as they can be
	float coverage;  // how much of the pixel is inside outline and clips; already applied
	vec4 color;      // the element's color
	vec4 p0;         // MaterialVisual::p0 to p3
	vec4 p1;
	vec4 p2;
	vec4 p3;
	vec4 image;      // where the image is in its texture: use elementImage()
#if PLUM_MATERIAL_TIME
	float time;      // seconds, for files that define MATERIAL_USES_TIME; starts again every hour
#endif
};

// The element's image at `uv` (0 to 1 from its top left corner; outside, the edge goes on).
// White without an image.
vec4 elementImage(Element element, vec2 uv)
{
	vec4 color = texture2D(s_image, mix(element.image.xy, element.image.zw, clamp(uv, 0.0, 1.0)));
	if (color.a <= 0.0) {
		return vec4_splat(0.0);
	}
	vec3 straight = color.rgb / color.a;
	return vec4(u_linear.x > 0.5 ? toSrgb(straight) : straight, color.a);
}
