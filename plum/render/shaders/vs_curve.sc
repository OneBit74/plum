$input a_position, a_color0, a_color1, a_texcoord0, a_texcoord1, a_texcoord2, a_texcoord3, a_texcoord4, a_texcoord5, a_texcoord6, a_texcoord7, a_normal, a_tangent
$output v_color0, v_color1, v_texcoord0, v_texcoord1, v_texcoord2, v_texcoord3, v_texcoord4, v_texcoord5, v_texcoord6, v_texcoord7, v_normal, v_tangent
// SPDX-License-Identifier: MPL-2.0

// Stroke pieces (see CurveVertex in render/draw_list.hpp): everything but the position is
// handed on unchanged.

#include <bgfx_shader.sh>
#include "color.sh"

void main()
{
	gl_Position = mul(u_viewProj, vec4(a_position, 0.0, 1.0));
	// A gradient with linear blending (CurveVertex::startAbgr): the colors in between are converted.
	bool gradient = u_linear.x > 0.5 && any(notEqual(a_color0, a_color1));
	v_texcoord3 = vec4(a_position, a_texcoord3.x, gradient ? 1.0 : 0.0);  // window position, clip table row (see clip.sh)
	v_color0 = gradient ? a_color0 : blendedColor(a_color0);  // premultiplied color at the piece's start
	v_color1 = gradient ? a_color1 : blendedColor(a_color1);  // and at its end
	v_texcoord0 = a_texcoord0;  // position relative to the piece's start, path units
	v_texcoord1 = a_texcoord1;  // control point and end, relative to the start
	v_texcoord2 = a_texcoord2;  // half widths, end shapes, dash cap
	v_texcoord4 = a_texcoord4;  // start cut
	v_texcoord5 = a_texcoord5;  // end cut
	v_texcoord6 = a_texcoord6;  // start limit
	v_texcoord7 = a_texcoord7;  // end limit
	v_normal = a_normal;        // arc length data
	v_tangent = a_tangent;      // dash pattern
}
