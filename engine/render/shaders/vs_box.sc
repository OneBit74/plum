$input a_position, a_color0, a_color1, a_texcoord0, a_texcoord1, a_texcoord2
$output v_color0, v_color1, v_texcoord0, v_texcoord1, v_texcoord2

#include <bgfx_shader.sh>

void main()
{
	gl_Position = mul(u_viewProj, vec4(a_position, 0.0, 1.0));
	v_color0 = a_color0;
	v_color1 = a_color1;
	v_texcoord0 = a_texcoord0;  // position relative to the box center
	v_texcoord1 = a_texcoord1;  // corner radii: top-left, top-right, bottom-right, bottom-left
	v_texcoord2 = a_texcoord2;  // half size, border width
}
