#version 450
#extension GL_EXT_multiview : require
// Fills the column "view + instance" of a 4x1 picture.
void main() {
   int column = gl_ViewIndex + gl_InstanceIndex;
   float x0 = -1.0 + 0.5 * float(column & 3), x1 = x0 + 0.5;
   vec2 corners[6] = vec2[6](vec2(x0, -1), vec2(x1, -1), vec2(x0, 1), vec2(x0, 1), vec2(x1, -1), vec2(x1, 1));
   gl_Position = vec4(corners[gl_VertexIndex % 6], 0.0, 1.0);
}
