#version 450
// Each instance fills one column of a 64x1 picture with the 16 numbers it was given, 8 bits each.
layout(location = 0) in uint a0;
layout(location = 1) in uint a1;
layout(location = 2) in uint a2;
layout(location = 3) in uint a3;
layout(location = 4) in uint a4;
layout(location = 5) in uint a5;
layout(location = 6) in uint a6;
layout(location = 7) in uint a7;
layout(location = 8) in uint a8;
layout(location = 9) in uint a9;
layout(location = 10) in uint a10;
layout(location = 11) in uint a11;
layout(location = 12) in uint a12;
layout(location = 13) in uint a13;
layout(location = 14) in uint a14;
layout(location = 15) in uint a15;
layout(location = 0) flat out uvec4 given;
void main() {
   float x0 = -1.0 + float(gl_InstanceIndex) / 32.0, x1 = x0 + 1.0 / 32.0;
   vec2 corners[6] = vec2[6](vec2(x0, -1), vec2(x1, -1), vec2(x0, 1), vec2(x0, 1), vec2(x1, -1), vec2(x1, 1));
   gl_Position = vec4(corners[gl_VertexIndex], 0.0, 1.0);
   given = uvec4(a0 | a1 << 8 | a2 << 16 | a3 << 24,
                 a4 | a5 << 8 | a6 << 16 | a7 << 24,
                 a8 | a9 << 8 | a10 << 16 | a11 << 24,
                 a12 | a13 << 8 | a14 << 16 | a15 << 24);
}
