$input v_color0, v_texcoord0, v_texcoord3
// SPDX-License-Identifier: MPL-2.0

// Lays a canvas over a target that takes the other encoding: light for a plain target (a
// browser's page, OpenGL's window, a host's frame buffer), or sRGB values for one in an sRGB
// format. Colors under alpha are converted, so translucent ones mix with what is there as the
// target blends.

#include <bgfx_shader.sh>

#if BGFX_SHADER_LANGUAGE_ESSL
// mediump could be a step off after the round trip through light.
precision highp float;
#endif

#include "color.sh"

SAMPLER2D(s_image, 0);  // RGBA8, premultiplied alpha

void main()
{
	vec4 color = texture2D(s_image, v_texcoord0);
	gl_FragColor = u_linear.x > 0.5 ? premultipliedToSrgb(color) : premultipliedToLight(color);
}
