#version 450
// Each instance fills one column of an 8x1 picture: the column and the red value say which
// instance the shader thinks it is.
layout(location = 0) out float red;
void main() {
   int i = gl_InstanceIndex;
   float x0 = -1.0 + 0.25 * float(i & 7), x1 = x0 + 0.25;
   vec2 corners[6] = vec2[6](vec2(x0, -1), vec2(x1, -1), vec2(x0, 1), vec2(x0, 1), vec2(x1, -1), vec2(x1, 1));
   // (An index that the vertex offset didn't bring to 0..5 is put outside the picture.)
   gl_Position = gl_VertexIndex >= 0 && gl_VertexIndex < 6 ? vec4(corners[gl_VertexIndex], 0.0, 1.0) : vec4(3.0, 3.0, 0.0, 1.0);
   red = float(i) / 255.0;
}
