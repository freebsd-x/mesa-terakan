#version 450
/* Each column is more opaque than the one before: 0 in the first, 1 in the last of 24. */
layout(location = 0) out vec4 o;
void main() { o = vec4(1.0, 0.0, 0.0, floor(gl_FragCoord.x) / 23.0); }
