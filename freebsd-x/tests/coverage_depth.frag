#version 450
/* As coverage.frag, and the depth too, which goes the same way as the alpha for the coverage. */
layout(location = 0) out vec4 o;
void main() { o = vec4(1.0, 0.0, 0.0, floor(gl_FragCoord.x) / 23.0); gl_FragDepth = 0.5; }
