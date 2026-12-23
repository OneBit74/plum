$input a_position, a_color0, a_texcoord0, a_texcoord3
$output v_color0, v_texcoord0, v_texcoord3
// SPDX-License-Identifier: MPL-2.0

#include <bgfx_shader.sh>
#include "color.sh"

void main()
{
	gl_Position = mul(u_viewProj, vec4(a_position, 0.0, 1.0));
	v_texcoord3 = vec4(a_position, a_texcoord3.x, 0.0);  // window position, clip table row (see clip.sh)
	v_color0 = blendedColor(a_color0);        // premultiplied tint
	v_texcoord0 = a_texcoord0;
}
