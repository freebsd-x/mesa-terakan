#version 450
/* Left of the middle is clipped, and the upper quarter, by distances of both halves of the array; the
 * second instance, red, is culled whole, while the first has a distance below 0 at one vertex only. */
out gl_PerVertex { vec4 gl_Position; float gl_PointSize; float gl_ClipDistance[5]; float gl_CullDistance[1]; };
layout(location = 0) out vec4 v;
void main() {
   vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2) * 2.0 - 1.0;
   gl_Position = vec4(p, 0.0, 1.0);
   gl_PointSize = 1.0;
   gl_ClipDistance[0] = p.x;
   gl_ClipDistance[1] = 1.0;
   gl_ClipDistance[2] = 1.0;
   gl_ClipDistance[3] = 1.0;
   gl_ClipDistance[4] = p.y + 0.5;
   gl_CullDistance[0] = gl_InstanceIndex == 1 ? -1.0 : float(gl_VertexIndex) - 0.5;
   v = gl_InstanceIndex == 1 ? vec4(1, 0, 0, 1) : vec4(0, 1, 0, 1);
}
