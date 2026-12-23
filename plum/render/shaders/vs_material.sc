$input a_position, a_color0, a_texcoord0, a_texcoord1, a_texcoord2, a_texcoord3, a_texcoord4, a_texcoord5, a_texcoord6, a_texcoord7, a_normal
$output v_color0, v_texcoord0, v_texcoord1, v_texcoord2, v_texcoord3, v_texcoord4, v_texcoord5, v_texcoord6, v_texcoord7, v_normal
// SPDX-License-Identifier: MPL-2.0
// Elements drawn by a program's shader; the fragment shader is put together by
// plum_add_shaders (material.sh, material_main.sh).

#include <bgfx_shader.sh>

void main()
{
	gl_Position = mul(u_viewProj, vec4(a_position, 0.0, 1.0));
	v_texcoord3 = vec4(a_position, a_texcoord3.x, 0.0);  // window position, clip table row (see clip.sh)
	v_color0 = a_color0;        // straight alpha, sRGB values
	v_texcoord0 = a_texcoord0;  // position relative to the element's center
	v_texcoord1 = a_texcoord1;  // corner radii
	v_texcoord2 = a_texcoord2;  // half size, time
	v_texcoord4 = a_texcoord4;  // parameters
	v_texcoord5 = a_texcoord5;
	v_texcoord6 = a_texcoord6;
	v_texcoord7 = a_texcoord7;
	v_normal = a_normal;        // the image's place in its texture
}
