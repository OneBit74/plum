$input v_texcoord0
// SPDX-License-Identifier: MIT-0

#include <bgfx_shader.sh>

SAMPLER2D(s_screen, 0);  // the UI, premultiplied alpha

void main()
{
	vec4 screen = texture2D(s_screen, v_texcoord0.xy);
	vec3 metal = vec3(0.55, 0.6, 0.65);  // where the UI is transparent
	gl_FragColor = vec4((screen.rgb + metal * (1.0 - screen.a)) * v_texcoord0.z, 1.0);
}
