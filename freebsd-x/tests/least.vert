#version 450
#extension GL_ARB_sparse_texture_clamp : require
/* Reads with a minimum level in the vertex shader too, with the sampler that has a bias of 1.5. */
layout(set = 0, binding = 0) uniform sampler2D pictures[5];
layout(location = 0) flat out vec3 from_vertex;
void main() {
   vec2 p = vec2(gl_VertexIndex == 1, gl_VertexIndex == 2);
   gl_Position = vec4(p * 4.0 - 1.0, 0.0, 1.0);
   vec2 x = vec2(4.0 / 64.0, 0.0), y = x.yx;
   from_vertex = vec3(textureGradClampARB(pictures[1], vec2(0.5), x, y, 4.25).x,
                      textureGradClampARB(pictures[1], vec2(0.5), x, y, 1.0).x,
                      textureGradClampARB(pictures[1], vec2(0.5), vec2(0.0), vec2(0.0), 2.25).x);
}
