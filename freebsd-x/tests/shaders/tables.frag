#version 450
// Small constant tables, which may be packed into one number of 32 or 64 bits.
layout(location = 0) flat in uint at; layout(location = 0) out vec4 color;
const vec2 corners[4] = vec2[](vec2(-1, -1), vec2(3, -1), vec2(-1, 3), vec2(0.5, 0.25));
const float weights[6] = float[](0.0625, 0.25, 0.375, 1.0, 15.9375, 0.5);
const int offsets[9] = int[](-50, 3, 17, 60, -4, 9, 33, 41, -20);
const uint bytes[8] = uint[](17u, 250u, 3u, 99u, 128u, 64u, 200u, 1u);
const uint bits[40] = uint[](7u, 9u, 9u, 7u, 7u, 9u, 7u, 9u, 7u, 9u, 9u, 7u, 7u, 9u, 7u, 9u, 7u, 9u, 9u, 7u,
                             7u, 9u, 7u, 9u, 7u, 9u, 9u, 7u, 7u, 9u, 7u, 9u, 7u, 9u, 9u, 9u, 7u, 9u, 7u, 9u);
void main() {
   uint i = at;
   vec4 f = vec4(corners[i % 4u], weights[i % 6u], 0.0);
   color = f + vec4(uvec4(offsets[i % 9u], bytes[i % 8u], bits[i % 40u], 0u));
}
