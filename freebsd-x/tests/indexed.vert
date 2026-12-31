#version 450
// Each instance fills one column of an 8x1 picture: the column and the red value say which
// instance the shader thinks it is.
layout(location = 0) out float red;
void main() {
   int i = gl_InstanceIndex;
   float x0 = -1.0 + 0.25 * float(i & 7), x1 = x0 + 0.25;
   vec2 corners[6] = vec2[6](vec2(x0, -1), vec2(x1, -1), vec2(x0, 1), vec2(x0, 1), vec2(x1, -1), vec2(x1, 1));
   // (An index that the vertex offset didn't bring to 0..5 is put outside the picture. Written
   // with a step and not with "in range ? corner : outside": that form stops the driver's shader
   // compiler at an assertion, sfn_virtualvalues.cpp:957; kept in indexed_asserts.vert.txt.)
   int v = gl_VertexIndex;
   float outside = float(v < 0 || v > 5);
   gl_Position = vec4(corners[v % 6] + vec2(4.0 * outside), 0.0, 1.0);
   red = float(i) / 255.0;
}
