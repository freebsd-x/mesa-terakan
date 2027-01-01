#version 450
/* Pixel (x, y) gathers the 2x2 texels whose upper left one is (x, y); the upper half of the
 * picture through a constant offset of one texel to the right. */
layout(push_constant) uniform Push { int which; } push;
layout(set = 0, binding = 0) uniform usampler2D image;
layout(location = 0) out uvec4 color;
void main() {
   vec2 at = (floor(gl_FragCoord.xy) + 1.0) / vec2(textureSize(image, 0));
   const ivec2 right = ivec2(1, 0);
   if (gl_FragCoord.y < 4.0) {
      color = push.which == 0 ? textureGatherOffset(image, at, right, 0) : push.which == 1 ? textureGatherOffset(image, at, right, 1) : push.which == 2 ? textureGatherOffset(image, at, right, 2) : textureGatherOffset(image, at, right, 3);
   } else {
      color = push.which == 0 ? textureGather(image, at, 0) : push.which == 1 ? textureGather(image, at, 1) : push.which == 2 ? textureGather(image, at, 2) : textureGather(image, at, 3);
   }
}
