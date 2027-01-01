#version 450
layout(push_constant) uniform Push { int which; } push;
layout(set = 0, binding = 0) uniform usampler2DMS image;
layout(location = 0) out vec4 color;
void main() { color = vec4(uvec4(texelFetch(image, ivec2(gl_FragCoord.xy), push.which).x, 0u, 0u, 255u)) / 255.0; }
