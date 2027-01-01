#version 450
/* Pixel (x, y) gathers the texels (x, y) to (x + 1, y + 1), moved by an offset that isn't constant,
 * or by another one for each pixel; or a texel for each of four offsets. */
layout(push_constant) uniform Push { ivec2 by; int how; int channel; } push;
layout(set = 0, binding = 0) uniform sampler2DShadow image;
layout(location = 0) out vec4 color;
const ivec2 four[4] = ivec2[4](ivec2(-8, 7), ivec2(3, -5), ivec2(0, 0), ivec2(7, -8));
void main() {
   vec2 at = (floor(gl_FragCoord.xy) + 1.0) / vec2(textureSize(image, 0));
   ivec2 by = push.how == 0 ? push.by : ivec2(gl_FragCoord.xy) % 16 - 8;
   color = push.how == 2 ? textureGatherOffsets(image, at, 0.5, four) : textureGatherOffset(image, at, 0.5, by);
}
