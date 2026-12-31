#version 450
layout(location = 0) in float red;
layout(location = 1) in float green;
layout(location = 0) out vec4 colour;
void main() { colour = vec4(red, green, 0.0, 1.0); }
