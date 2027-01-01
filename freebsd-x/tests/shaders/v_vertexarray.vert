#version 450
// An array indexed by the vertex index itself, which no instruction writes (this stopped the compiler).
void main() {
   vec2 corners[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(-1, 1), vec2(-1, 1), vec2(1, -1), vec2(1, 1));
   gl_Position = vec4(corners[gl_VertexIndex], 0.0, 1.0);
}
