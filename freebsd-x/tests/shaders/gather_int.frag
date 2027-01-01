#version 450
/* textureGather of whole numbers, which the driver shifts by half a texel: arrays of layers, cubes,
 * and arrays of textures. */
layout(set = 0, binding = 2) uniform isampler2DArray layers;
layout(set = 0, binding = 3) uniform usamplerCube cube;
layout(set = 0, binding = 4) uniform usamplerCubeArray cubes;
layout(set = 0, binding = 19) uniform usampler2D many[3];
layout(location = 0) in vec4 at;
layout(location = 0) out vec4 color;
void main() {
   color = vec4(textureGather(layers, at.xyz, 1)) + vec4(textureGather(cube, at.xyz, 2)) + vec4(textureGather(cubes, at, 3)) + vec4(textureGather(many[1], at.xy, 0));
}
