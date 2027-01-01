#version 450
/* An input that isn't said to be the sample's: it is where the pipeline has its invocations. */
layout(location = 0) in vec2 pixels;
layout(location = 0) out vec4 o;
void main() { o = vec4(fract(pixels) * 128.0, 0.0, 0.0) / 255.0; }
