#version 450
// Each instance fills one column of an 8x1 picture: the column and the red value say which
// instance the shader thinks it is.
layout(location = 0) out float red;
layout(location = 1) out float green;
layout(set = 0, binding = 0) readonly buffer Words { uint words[]; } buffer_;
void main() {
   int i = gl_InstanceIndex;
   float x0 = -1.0 + 0.25 * float(i & 7), x1 = x0 + 0.25;
   vec2 corners[6] = vec2[6](vec2(x0, -1), vec2(x1, -1), vec2(x0, 1), vec2(x0, 1), vec2(x1, -1), vec2(x1, 1));
   gl_Position = vec4(corners[gl_VertexIndex % 6], 0.0, 1.0);
   red = float(i) / 255.0;
   green = float(buffer_.words.length()) / 255.0;
}
