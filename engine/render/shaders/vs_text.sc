$input a_position, a_color0, a_texcoord0, a_texcoord1, a_texcoord2, a_texcoord3, a_texcoord4, a_texcoord5
$output v_color0, v_texcoord0, v_texcoord1, v_texcoord2, v_texcoord3, v_texcoord4, v_texcoord5, v_texcoord6

// Glyph quads arrive already dilated (see text_layout.hpp), so unlike the Slug reference
// vertex shader this one only transforms and passes data through.

#include <bgfx_shader.sh>

void main()
{
	gl_Position = mul(u_viewProj, vec4(a_position, 0.0, 1.0));
	v_texcoord3 = vec4(a_texcoord3.xy, a_position);  // clip: shape coordinates, window position
	v_texcoord4 = a_texcoord4;  // clip rect
	v_texcoord5 = vec4(a_texcoord3.zw, 0.0, 0.0);  // clip shape half size (< 0: none)
	v_texcoord6 = a_texcoord5;  // clip shape corner radii
	v_color0 = a_color0;
	v_texcoord0 = a_texcoord0;  // em-space sample position
	v_texcoord1 = a_texcoord1;  // band scale (xy) and offset (zw)
	v_texcoord2 = a_texcoord2;  // band location (xy) and band max (zw)
}
