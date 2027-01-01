#version 450
#extension GL_ARB_sparse_texture_clamp : require
/* Reads with a minimum level (shaderResourceMinLod): every level holds its own number, and reads
 * between two levels are mixed, so what comes back is the level. One pixel writes it all down. */
layout(set = 0, binding = 0) uniform sampler2D pictures[5];
layout(set = 0, binding = 1) buffer Found { float found[5][11]; float others[20]; };
layout(set = 0, binding = 2) uniform sampler2DArray layers;
layout(set = 0, binding = 3) uniform samplerCube cube;
layout(set = 0, binding = 4) uniform sampler3D deep;
layout(push_constant) uniform Push { ivec2 which; } push;
layout(location = 0) flat in vec3 from_vertex;
void main() {
   /* A step of a pixel is 4 texels of 64: level 2. */
   vec2 at = gl_FragCoord.xy * 4.0 / 64.0, x = vec2(4.0 / 64.0, 0.0), y = x.yx;
   bool here = ivec2(gl_FragCoord.xy) == ivec2(8);
   float f[11], o[20];
#define ONE(s) \
   f[0] = textureClampARB(pictures[s], at, 0.5).x; \
   f[1] = textureClampARB(pictures[s], at, 4.25).x; \
   f[2] = textureClampARB(pictures[s], at, 3.0, 1.25).x; \
   f[3] = textureClampARB(pictures[s], at, 5.0, 1.25).x; \
   f[4] = textureClampARB(pictures[s], vec2(0.5), 2.25).x; \
   f[5] = textureGradClampARB(pictures[s], at, x, y, 0.5).x; \
   f[6] = textureGradClampARB(pictures[s], at, x, y, 4.25).x; \
   f[7] = textureGradClampARB(pictures[s], at, vec2(0.0), vec2(0.0), 2.25).x; \
   f[8] = textureGradClampARB(pictures[s], at, x * 0.25, y, 3.25).x; \
   f[9] = textureClampARB(pictures[s], at, 20.0).x; \
   f[10] = textureOffsetClampARB(pictures[s], at, ivec2(3, -2), 4.25).x; \
   if (here && push.which.x == 0) for (int i = 0; i < 11; ++i) found[s][i] = f[i];
   ONE(0) ONE(1) ONE(2) ONE(3)
   /* Anisotropic, 16 texels by 4: of 4 reads at level 2. */
   f[0] = textureGradClampARB(pictures[4], at, x * 4.0, y, 0.5).x;
   f[1] = textureGradClampARB(pictures[4], at, x * 4.0, y, 3.5).x;
   f[2] = textureGradClampARB(pictures[4], at, x * 4.0, y, 5.25).x;
   /* The longer one along Y, 16 texels, and the other, 2 texels, made 8 along Y as well. */
   f[3] = textureGradClampARB(pictures[4], at, y * 4.0, x * 0.5, 3.0).x;
   if (here && push.which.x == 0) {
      for (int i = 0; i < 3; ++i) found[4][i] = f[i];
      found[4][7] = f[3];
   }

   o[0] = textureClampARB(layers, vec3(at, 1.0), 3.25).x;
   o[1] = textureClampARB(layers, vec3(at, 1.0), 0.5).x;
   o[2] = textureGradClampARB(layers, vec3(at, 1.0), x, y, 3.25).x;
   vec3 way = vec3(at * 2.0 - 1.0, 1.0);
   o[3] = textureClampARB(cube, way, 3.25).x;
   o[4] = textureClampARB(cube, way, 0.5).x;
   o[5] = textureGradClampARB(cube, vec3(0.1, 0.2, 1.0), vec3(0.0), vec3(0.0), 3.25).x;
   o[6] = textureClampARB(deep, vec3(at, 0.5), 3.25).x;
   o[7] = textureGradClampARB(deep, vec3(at, 0.5), vec3(0.0, 0.0, x.x), vec3(0.0), 1.5).x;
   o[8] = from_vertex.x; o[9] = from_vertex.y; o[10] = from_vertex.z;
   /* Anisotropic and askew: nearly along each other, both 16 texels long or one 5, with what isn't
    * reached (which must be as without a minimum), reached a little, and far above. */
   vec2 a = vec2(16.0, 0.0) / 64.0, b = vec2(15.9, 1.8) / 64.0, c = vec2(4.0, 3.0) / 64.0;
   o[11] = textureGradClampARB(pictures[4], at, a, b, 3.0).x;
   o[12] = textureGradClampARB(pictures[4], at, b, a, 4.75).x;
   o[13] = textureGradClampARB(pictures[4], at, a, c, 2.75).x;
   o[14] = textureGradClampARB(pictures[4], at, c, a, 0.0).x - textureGrad(pictures[4], at, c, a).x;
   /* Without anisotropy the longer one alone decides. */
   o[15] = textureGradClampARB(pictures[0], at, a, b, 3.0).x;
   o[16] = textureGradClampARB(pictures[0], at, c * 2.0, c, 1.5).x;
   /* At no right angle, but with a minor axis of 4 texels, just above the minimum: as without. */
   vec2 d = vec2(8.0, 4.0) * sqrt(0.5) / 64.0, e = vec2(-d.x, d.y);
   o[17] = textureGradClampARB(pictures[4], at, d, e, 1.926).x - textureGrad(pictures[4], at, d, e).x;
   /* Both long, 11.3 texels, with a minor axis of 1. */
   d = vec2(16.0, 1.0) * sqrt(0.5) / 64.0; e = vec2(-d.x, d.y);
   o[18] = textureGradClampARB(pictures[4], at, d, e, 3.0).x;
   o[19] = 0.0;
   if (here && push.which.x == 0) for (int i = 0; i < 20; ++i) others[i] = o[i];
   /* A sampler picked by the second of two numbers. */
   ivec2 pair = push.which * ivec2(gl_FragCoord.x > 0.0) + ivec2(0, 0);
   float picked = textureClampARB(pictures[pair.y], at, 4.25).x;
   if (here && push.which.x != 0) found[4][3 + push.which.y] = picked;
}
