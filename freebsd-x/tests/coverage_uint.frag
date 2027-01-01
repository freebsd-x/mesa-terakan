#version 450
/* The same in an integer image: there is no alpha to coverage. */
layout(location = 0) out uvec4 o;
void main() { o = uvec4(255, 0, 0, uint(round(floor(gl_FragCoord.x) / 23.0 * 255.0))); }
