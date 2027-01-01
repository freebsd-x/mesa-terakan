#version 450
layout(constant_id = 0) const uint one = 0;
layout(binding = 0) uniform sampler2D picture;
layout(location = 0) out uvec4 colour;
const vec2 middle = vec2(0.5);
uint all4(vec4 texels)
{
   uvec4 bytes = uvec4(round(255.0 * texels));
   return bytes.x | (bytes.y << 8) | (bytes.z << 16) | (bytes.w << 24);
}
void main()
{
   vec4 red = textureGather(picture, middle, 0), green = textureGather(picture, middle, 1);
   vec4 blue = textureGather(picture, middle, 2), alpha = textureGather(picture, middle, 3);
   if (one != 0)
      colour = uvec4(round(255.0 * vec4(red.x, green.y, blue.z, alpha.w))) * 0x01010101u;
   else
      colour = uvec4(all4(red), all4(green), all4(blue), all4(alpha));
}
