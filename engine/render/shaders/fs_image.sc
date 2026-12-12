$input v_color0, v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_image, 0);  // RGBA8, premultiplied alpha, mipmapped

void main()
{
	// Both factors are premultiplied, so their product is too.
	gl_FragColor = texture2D(s_image, v_texcoord0) * v_color0;
}
