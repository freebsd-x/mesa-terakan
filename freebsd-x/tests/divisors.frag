#version 450
layout(location = 0) flat in uvec4 given;
layout(location = 0) out uvec4 colour;
void main() { colour = given; }
