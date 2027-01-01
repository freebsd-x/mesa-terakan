#version 450
#extension GL_ARB_shader_viewport_layer_array : require
out gl_PerVertex { vec4 gl_Position; float gl_PointSize; float gl_ClipDistance[2]; };
layout(location = 0) in vec4 at;
void main() { gl_Position = at; gl_ClipDistance[1] = at.x; gl_ClipDistance[0] = at.y; gl_PointSize = at.z; gl_Layer = int(at.w); }
