#version 450
out gl_PerVertex { vec4 gl_Position; float gl_PointSize; float gl_ClipDistance[5]; float gl_CullDistance[2]; };
layout(location = 0) in vec4 at;
layout(location = 0) out vec4 v;
void main() {
   gl_Position = at; gl_PointSize = 3.0;
   for (int i = 0; i < 5; ++i) gl_ClipDistance[i] = at.x + float(i);
   gl_CullDistance[0] = at.y; gl_CullDistance[1] = at.z; v = at;
}
