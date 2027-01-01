#version 450
/* Which level is read, and what textureQueryLod says: every level holds its own number, and reads
 * between two levels are mixed, so what comes back is the level. One pixel writes it all down. */
layout(set = 0, binding = 0) uniform sampler2D pictures[4];
layout(push_constant) uniform Push { int which; } push;
layout(set = 0, binding = 1) buffer Found { float found[4][15]; };
void main() {
   /* A step of a pixel is 4 texels of 64: level 2. */
   vec2 at = gl_FragCoord.xy * 4.0 / 64.0, x = vec2(4.0 / 64.0, 0.0), y = x.yx;
   float f[15];
#define ONE(s) \
   f[0] = texture(pictures[s], at).x; \
   f[1] = texture(pictures[s], at, 1.25).x; \
   f[2] = textureLod(pictures[s], at, 2.0).x; \
   f[3] = textureGrad(pictures[s], at, x, y).x; \
   f[4] = texture(pictures[s], vec2(0.5)).x; \
   f[5] = textureGrad(pictures[s], at, vec2(0.0), vec2(0.0)).x; \
   f[6] = textureQueryLod(pictures[s], at).x; \
   f[7] = textureQueryLod(pictures[s], at).y; \
   f[8] = textureQueryLod(pictures[s], vec2(0.5)).x; \
   f[9] = textureQueryLod(pictures[s], vec2(0.5)).y; \
   f[10] = textureQueryLod(pictures[s], at / 8.0).x; \
   f[11] = textureQueryLod(pictures[s], at / 8.0).y; \
   if (here && push.which == s) for (int i = 0; i < 12; ++i) found[s][i] = f[i];
   bool here = ivec2(gl_FragCoord.xy) == ivec2(8);
   ONE(0) ONE(1) ONE(2) ONE(3)
   float picked[3];
   picked[0] = textureQueryLod(pictures[push.which], at).x;
   picked[1] = float(textureQueryLevels(pictures[push.which]));
   picked[2] = texture(pictures[push.which], at).x;
   if (here) for (int i = 0; i < 3; ++i) found[push.which][12 + i] = picked[i];
}
