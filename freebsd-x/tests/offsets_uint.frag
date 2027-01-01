#version 450
/* Pixel (x, y) gathers the texels (x, y) to (x + 1, y + 1), moved by an offset that isn't constant,
 * or by another one for each pixel; or a texel for each of four offsets. */
layout(push_constant) uniform Push { ivec2 by; int how; int channel; } push;
layout(set = 0, binding = 0) uniform usampler2D image;
layout(location = 0) out uvec4 color;
const ivec2 four[4] = ivec2[4](ivec2(-8, 7), ivec2(3, -5), ivec2(0, 0), ivec2(7, -8));
void main() {
   vec2 at = (floor(gl_FragCoord.xy) + 1.0) / vec2(textureSize(image, 0));
   ivec2 by = push.how == 0 ? push.by : ivec2(gl_FragCoord.xy) % 16 - 8;
#define GATHER(c) (push.how == 2 ? textureGatherOffsets(image, at, four, c) : textureGatherOffset(image, at, by, c))
   color = push.channel == 0 ? GATHER(0) : push.channel == 1 ? GATHER(1) : push.channel == 2 ? GATHER(2) : GATHER(3);
}
