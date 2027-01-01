#version 450
/* One value for each pixel of each sample; the sample is chosen by the pipeline's mask. */
layout(push_constant) uniform Push { int which; } push;
layout(location = 0) out vec4 color;
void main() { color = vec4(ivec4(gl_FragCoord.x, gl_FragCoord.y, push.which + 1, 255)) / 255.0; }
