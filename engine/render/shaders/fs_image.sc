$input v_color0, v_texcoord0, v_texcoord3, v_texcoord4, v_texcoord5, v_texcoord6

#include <bgfx_shader.sh>

#if BGFX_SHADER_LANGUAGE_ESSL
// Clip coordinates are window pixels; mediump cannot hold them exactly.
precision highp float;
#endif

#include "clip.sh"

SAMPLER2D(s_image, 0);  // RGBA8, premultiplied alpha, mipmapped

void main()
{
	// Both factors are premultiplied, so their product is too.
	gl_FragColor = texture2D(s_image, v_texcoord0) * v_color0 *
	               clipCoverage(v_texcoord3, v_texcoord4, v_texcoord5, v_texcoord6);
}
