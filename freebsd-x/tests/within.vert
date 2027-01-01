#version 450
layout(push_constant) uniform Push { float depth; } push;
void main() {
   vec2 p = vec2(gl_VertexIndex == 1, gl_VertexIndex == 2);
   gl_Position = vec4(p * 4.0 - 1.0, push.depth, 1.0);
}
