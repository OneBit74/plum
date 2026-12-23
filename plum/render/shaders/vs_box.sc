$input a_position, a_color0, a_color1, a_texcoord0, a_texcoord1, a_texcoord2, a_texcoord3
$output v_color0, v_color1, v_texcoord0, v_texcoord1, v_texcoord2, v_texcoord3
// SPDX-License-Identifier: MPL-2.0

#include <bgfx_shader.sh>
#include "color.sh"

void main()
{
	gl_Position = mul(u_viewProj, vec4(a_position, 0.0, 1.0));
	// A gradient with linear blending (BoxVertex::clip): the colors in between are converted.
	bool gradient = a_texcoord3.x < -0.5;
	float row = gradient ? -1.0 - a_texcoord3.x : a_texcoord3.x;
	v_texcoord3 = vec4(a_position, row, gradient ? 1.0 : 0.0);  // window position, clip table row (see clip.sh)
	v_color0 = gradient ? a_color0 : blendedColor(a_color0);
	v_color1 = gradient ? a_color1 : blendedColor(a_color1);
	v_texcoord0 = a_texcoord0;  // position relative to the box center
	v_texcoord1 = a_texcoord1;  // corner radii: top-left, top-right, bottom-right, bottom-left
	v_texcoord2 = a_texcoord2;  // half size, border width
}
