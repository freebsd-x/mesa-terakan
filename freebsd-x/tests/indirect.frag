#version 450
layout(location = 0) in float red;
layout(location = 0) out vec4 colour;
layout(push_constant) uniform Draw { float green; } draw;
void main() { colour = vec4(red, draw.green, 0.0, 1.0); }
