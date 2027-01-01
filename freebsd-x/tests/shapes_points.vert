#version 450
/* Four points, 16 pixels apart, or a line, of a 32x32 picture. */
layout(push_constant) uniform Push { int kind; float size; } push;
void main() {
   vec2 at = push.kind == 1 ? vec2(4.0 + 24.0 * float(gl_VertexIndex), 16.0) : push.kind == 2 ? vec2(16.0, 4.0 + 24.0 * float(gl_VertexIndex)) : vec2(8 + 16 * (gl_VertexIndex & 1), 8 + 16 * (gl_VertexIndex >> 1));
   gl_Position = vec4(at / 16.0 - 1.0, 0.0, 1.0);
   gl_PointSize = push.size;
}
