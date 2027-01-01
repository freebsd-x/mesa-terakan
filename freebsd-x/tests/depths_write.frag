#version 450
/* Another depth for each pixel of each sample; the sample is chosen by the pipeline's mask. */
layout(push_constant) uniform Push { int which; } push;
void main() { gl_FragDepth = float(push.which * 1024 + int(gl_FragCoord.y) * 32 + int(gl_FragCoord.x) + 1) / 65535.0; }
