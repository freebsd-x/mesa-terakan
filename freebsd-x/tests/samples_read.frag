#version 450
layout(push_constant) uniform Push { int which; } push;
layout(set = 0, binding = 0) uniform sampler2DMS image;
layout(location = 0) out vec4 color;
void main() { color = texelFetch(image, ivec2(gl_FragCoord.xy), push.which); }
