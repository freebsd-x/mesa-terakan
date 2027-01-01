#version 450
/* The depth of a sample, in 65535ths, as two bytes. */
layout(push_constant) uniform Push { int which; } push;
layout(set = 0, binding = 0) uniform sampler2DMS image;
layout(location = 0) out vec4 color;
void main() {
   int n = int(round(texelFetch(image, ivec2(gl_FragCoord.xy), push.which).x * 65535.0));
   color = vec4(ivec4(n & 255, n >> 8, 0, 255)) / 255.0;
}
