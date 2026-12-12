$input v_color0

#include <bgfx_shader.sh>

// Vertex colors arrive premultiplied, so blending is ONE, INV_SRC_ALPHA.
void main()
{
	gl_FragColor = v_color0;
}
