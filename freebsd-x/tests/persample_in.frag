#version 450
/* An input that is the sample's. */
layout(location = 0) sample in vec2 pixels;
layout(location = 0) out vec4 o;
void main() { o = vec4(fract(pixels) * 128.0, 0.0, 0.0) / 255.0; }
