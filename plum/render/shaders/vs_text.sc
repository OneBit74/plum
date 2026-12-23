$input a_position, a_color0, a_texcoord0, a_texcoord1, a_texcoord2, a_texcoord3
$output v_color0, v_texcoord0, v_texcoord1, v_texcoord2, v_texcoord3
// SPDX-License-Identifier: MPL-2.0

// Glyph quads arrive already dilated (see text_layout.hpp), so unlike the Slug reference
// vertex shader this one only transforms and passes data through.

#include <bgfx_shader.sh>
#include "color.sh"

void main()
{
	gl_Position = mul(u_viewProj, vec4(a_position, 0.0, 1.0));
	v_texcoord3 = vec4(a_position, a_texcoord3.y, a_texcoord3.x);  // window position, clip table row (see clip.sh), darkening
	v_color0 = blendedColor(a_color0);
	v_texcoord0 = a_texcoord0;  // em-space sample position
	v_texcoord1 = a_texcoord1;  // band scale (xy) and offset (zw)
	v_texcoord2 = a_texcoord2;  // band location (xy) and band max (zw)
}
