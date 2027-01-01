#version 450
/* A triangle over all; `pixels` is the position in pixels, of 24 by 20. */
layout(location = 0) out vec2 pixels;
void main()
{
   vec2 at = vec2(gl_VertexIndex == 1 ? 2.0 : 0.0, gl_VertexIndex == 2 ? 2.0 : 0.0);
   pixels = at * vec2(24.0, 20.0);
   gl_Position = vec4(at * 2.0 - 1.0, 0.0, 1.0);
}
