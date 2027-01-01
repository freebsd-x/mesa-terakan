#version 450
out gl_PerVertex { vec4 gl_Position; float gl_ClipDistance[3]; };
layout(location = 0) in vec4 at;
layout(location = 0) out vec4 v;
void main() { gl_Position = at; gl_ClipDistance[0] = at.x; gl_ClipDistance[1] = at.y; gl_ClipDistance[2] = at.z; v = at; }
